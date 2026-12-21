#include "platform.h" // Should be kept first
#include "BoardState.h"
#include "BoardStateSQLite.h"

#include <SDL.h>
#include "sqlite3.h"

#include <cmath>
#include <functional>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>

BoardState::SQLiteHandle::~SQLiteHandle() {
	Reset();
}

bool BoardState::SQLiteHandle::Reset() {
	if (!ptr) return true;
	const int r = sqlite3_close_v2(ptr);
	ptr = nullptr;
	return r == SQLITE_OK;
}

void BoardState::SetFilename(const std::string &f) {
	filename = f;
}

sqlite3 *BoardState::EnsureDatabase(bool create) {
	if (create && readOnly) return nullptr;
	if (!sqldb && !Open(create)) return nullptr;
	if (!Init()) return nullptr;
	return sqldb;
}

namespace {
using BoardStateSQLite::BindText;
using BoardStateSQLite::ColumnText;
using BoardStateSQLite::Prepare;

constexpr int kCurrentSchemaVersion = 16;

bool TableExists(sqlite3 *db, const char *table) {
	auto stmt = Prepare(db, "SELECT 1 FROM sqlite_master WHERE type='table' AND name=? LIMIT 1;");
	if (!stmt || !BindText(stmt.get(), 1, table)) return false;
	return sqlite3_step(stmt.get()) == SQLITE_ROW;
}

bool EnsureColumn(sqlite3 *db, const char *table, const char *column, const char *definition) {
	const std::string pragma = std::string("PRAGMA table_info(") + table + ");";
	auto stmt = Prepare(db, pragma.c_str());
	if (!stmt) return false;
	bool found = false;
	int result;
	while ((result = sqlite3_step(stmt.get())) == SQLITE_ROW) {
		if (ColumnText(stmt.get(), 1) == column) found = true;
	}
	if (result != SQLITE_DONE) return false;
	if (found) return true;
	const std::string sql = std::string("ALTER TABLE ") + table + " ADD COLUMN " + column + " " + definition + ";";
	return BoardStateSQLite::Exec(db, sql.c_str());
}
}

bool BoardState::InitAnnotations() {
	static const char sql[] =
	    "CREATE TABLE IF NOT EXISTS annotations("
	    "ID INTEGER PRIMARY KEY AUTOINCREMENT,"
	    "VISIBLE INTEGER,"
	    "PIN TEXT,"
	    "PART TEXT,"
	    "NET TEXT,"
	    "POSX REAL,"
	    "POSY REAL,"
	    "SIDE INTEGER,"
	    "NOTE TEXT,"
	    "LABELX REAL DEFAULT 0,"
	    "LABELY REAL DEFAULT 0,"
	    "ALIGN INTEGER DEFAULT 1);";
	if (!BoardStateSQLite::Exec(sqldb, sql)) return false;
	if (!EnsureColumn(sqldb, "annotations", "LABELX", "REAL DEFAULT 0")) return false;
	if (!EnsureColumn(sqldb, "annotations", "LABELY", "REAL DEFAULT 0")) return false;
	if (!EnsureColumn(sqldb, "annotations", "ALIGN", "INTEGER DEFAULT 1")) return false;
	return BoardStateSQLite::Exec(sqldb, "CREATE INDEX IF NOT EXISTS idx_annotations_visible ON annotations(VISIBLE);");
}

bool BoardState::Init() {
	if (!sqldb) return false;
	if (initialized) return true;
	auto version = Prepare(sqldb, "PRAGMA user_version;");
	if (!version) return false;
	const int schema = sqlite3_step(version.get()) == SQLITE_ROW ? sqlite3_column_int(version.get(), 0) : -1;
	version.reset();
	if (schema < 0) return false;
	if (schema > kCurrentSchemaVersion) {
		SDL_LogError(SDL_LOG_CATEGORY_ERROR,
		             "BoardState database schema version %d is newer than supported version %d",
		             schema, kCurrentSchemaVersion);
		return false;
	}
	if (schema == kCurrentSchemaVersion) {
		initialized = true;
		return true;
	}
	if (readOnly) {
		if (schema >= 13 && schema < kCurrentSchemaVersion) {
			initialized = true;
			return true;
		}
		SDL_LogError(SDL_LOG_CATEGORY_ERROR,
		             "BoardState database is read-only and requires migration from schema version %d", schema);
		return false;
	}
	if (!BoardStateSQLite::BeginSavepoint(sqldb, "board_schema")) return false;
	auto rollback = [this]() {
		SDL_LogError(SDL_LOG_CATEGORY_ERROR, "Could not migrate board state: %s", sqlite3_errmsg(sqldb));
		BoardStateSQLite::FinishSavepoint(sqldb, "board_schema", false);
		return false;
	};

	static const char sql[] =
	    "CREATE TABLE IF NOT EXISTS renames("
	    "id INTEGER PRIMARY KEY AUTOINCREMENT,"
	    "type TEXT NOT NULL,"
	    "original TEXT NOT NULL,"
	    "alias TEXT NOT NULL,"
	    "UNIQUE(type, original));"
	    "CREATE TABLE IF NOT EXISTS net_merge_survivors("
	    "absorbed TEXT PRIMARY KEY NOT NULL, survivor TEXT NOT NULL);"
	    "CREATE TABLE IF NOT EXISTS measurements("
	    "id INTEGER PRIMARY KEY AUTOINCREMENT,"
	    "component TEXT NOT NULL UNIQUE,"
	    "value TEXT NOT NULL);"
	    "CREATE TABLE IF NOT EXISTS transistor_subtypes("
	    "component TEXT NOT NULL PRIMARY KEY,"
	    "subtype TEXT NOT NULL,"
	    "r1 TEXT NOT NULL DEFAULT '',"
	    "r2 TEXT NOT NULL DEFAULT '');"
	    "CREATE TABLE IF NOT EXISTS capacitor_dielectrics("
	    "component TEXT NOT NULL PRIMARY KEY,"
	    "dielectric TEXT NOT NULL);"
	    "CREATE TABLE IF NOT EXISTS component_max_voltages("
	    "component TEXT NOT NULL PRIMARY KEY,"
	    "volts REAL NOT NULL CHECK(volts > 0));"
	    "CREATE TABLE IF NOT EXISTS component_tolerances("
	    "component TEXT NOT NULL PRIMARY KEY,"
	    "tolerance TEXT NOT NULL);"
	    "CREATE TABLE IF NOT EXISTS pin_max_voltages("
	    "component TEXT NOT NULL,"
	    "number TEXT NOT NULL,"
	    "volts REAL NOT NULL CHECK(volts > 0),"
	    "PRIMARY KEY(component, number));"
	    "CREATE TABLE IF NOT EXISTS component_types("
	    "component TEXT NOT NULL PRIMARY KEY,"
	    "type INTEGER NOT NULL);"
	    "CREATE TABLE IF NOT EXISTS component_ic_details("
	    "component TEXT NOT NULL PRIMARY KEY,"
	    "name TEXT NOT NULL,"
	    "top_mark TEXT NOT NULL);"
	    "CREATE TABLE IF NOT EXISTS component_sources("
	    "component TEXT NOT NULL PRIMARY KEY,"
	    "manufacturer TEXT NOT NULL,"
	    "part_number TEXT NOT NULL);"
	    "CREATE TABLE IF NOT EXISTS component_merges("
	    "survivor TEXT NOT NULL,"
	    "absorbed TEXT NOT NULL UNIQUE,"
	    "PRIMARY KEY(survivor, absorbed));"
	    "CREATE TABLE IF NOT EXISTS test_pad_splits("
	    "source TEXT NOT NULL PRIMARY KEY, detached TEXT NOT NULL UNIQUE, pin TEXT NOT NULL,"
	    "x REAL NOT NULL, y REAL NOT NULL, radius REAL NOT NULL,"
	    "retained_x REAL NOT NULL, retained_y REAL NOT NULL);"
	    "CREATE TABLE IF NOT EXISTS net_voltages("
	    "net TEXT NOT NULL PRIMARY KEY,"
	    "expected REAL,"
	    "actual REAL);"
	    "CREATE TABLE IF NOT EXISTS component_empty("
	    "component TEXT NOT NULL PRIMARY KEY, state INTEGER NOT NULL DEFAULT 2);"
	    "CREATE TABLE IF NOT EXISTS board_revisions("
	    "revision TEXT NOT NULL PRIMARY KEY);"
	    "CREATE TABLE IF NOT EXISTS active_revision("
	    "id INTEGER PRIMARY KEY CHECK(id = 1),"
	    "revision TEXT NOT NULL);"
	    "CREATE TABLE IF NOT EXISTS revision_component_states("
	    "revision TEXT NOT NULL,"
	    "component TEXT NOT NULL,"
	    "state INTEGER NOT NULL,"
	    "PRIMARY KEY(revision, component));"
	    "CREATE TABLE IF NOT EXISTS revision_component_measurements("
	    "revision TEXT NOT NULL, component TEXT NOT NULL, value TEXT NOT NULL,"
	    "PRIMARY KEY(revision, component));"
	    "CREATE TABLE IF NOT EXISTS pin_empty("
	    "pin TEXT NOT NULL PRIMARY KEY);"
	    "CREATE TABLE IF NOT EXISTS test_pad_shapes("
	    "pin TEXT NOT NULL PRIMARY KEY,"
	    "shape INTEGER NOT NULL);"
	    "CREATE TABLE IF NOT EXISTS test_pad_outlines("
	    "component TEXT NOT NULL PRIMARY KEY,"
	    "shape INTEGER NOT NULL);"
	    "CREATE TABLE IF NOT EXISTS pin_deleted("
	    "pin TEXT NOT NULL PRIMARY KEY);"
	    "CREATE TABLE IF NOT EXISTS component_offsets("
	    "component TEXT NOT NULL PRIMARY KEY,"
	    "dx REAL NOT NULL,"
	    "dy REAL NOT NULL,"
	    "angle REAL NOT NULL DEFAULT 0);"
	    "CREATE TABLE IF NOT EXISTS component_sizes("
	    "component TEXT NOT NULL PRIMARY KEY,"
	    "w REAL NOT NULL, h REAL NOT NULL, outline_only INTEGER NOT NULL DEFAULT 0,"
	    "pin_scale REAL NOT NULL DEFAULT 1);"
	    "CREATE TABLE IF NOT EXISTS aligned_pin_edges("
	    "component TEXT NOT NULL, pin TEXT NOT NULL, edge INTEGER NOT NULL,"
	    "PRIMARY KEY(component, pin));"
	    "CREATE TABLE IF NOT EXISTS component_packages("
	    "component TEXT NOT NULL PRIMARY KEY,"
	    "package TEXT NOT NULL);"
	    "CREATE TABLE IF NOT EXISTS pin_nets("
	    "pin TEXT NOT NULL PRIMARY KEY,"
	    "net TEXT NOT NULL);"
	    "CREATE TABLE IF NOT EXISTS pin_functions("
	    "pin TEXT NOT NULL PRIMARY KEY,"
	    "function TEXT NOT NULL);"
	    "CREATE TABLE IF NOT EXISTS component_datasheets("
	    "component TEXT NOT NULL PRIMARY KEY,"
	    "path TEXT NOT NULL);"
	    "CREATE TABLE IF NOT EXISTS datasheet_pin_descriptions("
	    "pin TEXT NOT NULL PRIMARY KEY,"
	    "description TEXT NOT NULL);"
	    "CREATE TABLE IF NOT EXISTS user_components("
	    "name TEXT NOT NULL PRIMARY KEY,"
	    "x REAL NOT NULL,"
	    "y REAL NOT NULL,"
	    "w REAL NOT NULL DEFAULT 80,"
	    "h REAL NOT NULL DEFAULT 40,"
	    "side INTEGER NOT NULL DEFAULT 0,"
	    "revision TEXT NOT NULL DEFAULT '');"
	    "CREATE TABLE IF NOT EXISTS user_bga("
	    "name TEXT NOT NULL PRIMARY KEY,"
	    "x REAL NOT NULL,"
	    "y REAL NOT NULL,"
	    "rows INTEGER NOT NULL DEFAULT 4,"
	    "cols INTEGER NOT NULL DEFAULT 4,"
	    "pitch REAL NOT NULL DEFAULT 20,"
	    "ball_d REAL NOT NULL DEFAULT 10,"
	    "side INTEGER NOT NULL DEFAULT 0,"
	    "padding REAL NOT NULL DEFAULT 20,"
	    "revision TEXT NOT NULL DEFAULT '');"
	    "CREATE TABLE IF NOT EXISTS user_component_pins("
	    "comp TEXT NOT NULL,"
	    "number TEXT NOT NULL,"
	    "x REAL NOT NULL,"
	    "y REAL NOT NULL,"
	    "diameter REAL NOT NULL DEFAULT 10,"
	    "PRIMARY KEY(comp, number));"
	    "CREATE TRIGGER IF NOT EXISTS manual_pad_position AFTER INSERT ON user_component_pins "
	    "BEGIN DELETE FROM aligned_pin_edges WHERE component=new.comp AND pin=new.comp || ':' || new.number; END;"
	    "CREATE TABLE IF NOT EXISTS view_state("
	    "id INTEGER PRIMARY KEY CHECK(id = 1),"
	    "scale REAL NOT NULL,"
	    "dx REAL NOT NULL,"
	    "dy REAL NOT NULL);"
	    "CREATE TABLE IF NOT EXISTS selected_components("
	    "component TEXT NOT NULL PRIMARY KEY);"
	    "CREATE TABLE IF NOT EXISTS selected_pin("
	    "id INTEGER PRIMARY KEY CHECK(id = 1),"
	    "pin TEXT NOT NULL);";

	if (schema < 1 && sqlite3_exec(sqldb, sql, nullptr, nullptr, nullptr) != SQLITE_OK) return rollback();

	static const struct { const char *table, *column, *definition; } columns[] = {
	    {"component_offsets", "angle", "REAL NOT NULL DEFAULT 0"},
	    {"component_sizes", "outline_only", "INTEGER NOT NULL DEFAULT 0"},
	    {"component_sizes", "pin_scale", "REAL NOT NULL DEFAULT 1"},
	    {"user_bga", "padding", "REAL NOT NULL DEFAULT 20"},
	    {"view_state", "rotation", "INTEGER NOT NULL DEFAULT 0"},
	    {"user_components", "revision", "TEXT NOT NULL DEFAULT ''"},
	    {"user_bga", "revision", "TEXT NOT NULL DEFAULT ''"},
	    {"transistor_subtypes", "r1", "TEXT NOT NULL DEFAULT ''"},
	    {"transistor_subtypes", "r2", "TEXT NOT NULL DEFAULT ''"},
	    {"component_empty", "state", "INTEGER NOT NULL DEFAULT 2"},
	};
	if (schema < 1) {
		for (const auto &column : columns)
			if (!EnsureColumn(sqldb, column.table, column.column, column.definition)) return rollback();
	}
	if (schema < 2 && !EnsureColumn(sqldb, "view_state", "side", "INTEGER NOT NULL DEFAULT 0")) return rollback();
	if (schema < 3 && !InitBOM()) return rollback();
	if (schema < 13) {
		for (const char *column : {"u", "v", "radius"})
			if (!EnsureColumn(sqldb, "aligned_pin_edges", column, "REAL NOT NULL DEFAULT 0")) return rollback();
		if (sqlite3_exec(sqldb, "CREATE TABLE IF NOT EXISTS deleted_components(component TEXT NOT NULL PRIMARY KEY);",
		                 nullptr, nullptr, nullptr) != SQLITE_OK) return rollback();
		if (sqlite3_exec(sqldb, "CREATE TABLE IF NOT EXISTS revision_hidden_components("
		                 "revision TEXT NOT NULL, component TEXT NOT NULL, PRIMARY KEY(revision, component));",
		                 nullptr, nullptr, nullptr) != SQLITE_OK) return rollback();
		for (const char *column : {"dx", "dy", "angle"})
			if (!EnsureColumn(sqldb, "component_merges", column, "REAL NOT NULL DEFAULT 0")) return rollback();
		if (!EnsureColumn(sqldb, "component_merges", "mirrored", "INTEGER NOT NULL DEFAULT 0")) return rollback();
		if (!EnsureColumn(sqldb, "component_offsets", "mirrored", "INTEGER NOT NULL DEFAULT 0")) return rollback();
		if (sqlite3_exec(sqldb, "CREATE TABLE IF NOT EXISTS revision_pin_nets("
		                 "revision TEXT NOT NULL, pin TEXT NOT NULL, net TEXT NOT NULL, PRIMARY KEY(revision, pin));",
		                 nullptr, nullptr, nullptr) != SQLITE_OK) return rollback();
		if (sqlite3_exec(sqldb, "CREATE TABLE IF NOT EXISTS daughterboard_outlines("
		                 "id INTEGER PRIMARY KEY AUTOINCREMENT, vertices TEXT NOT NULL);",
		                 nullptr, nullptr, nullptr) != SQLITE_OK) return rollback();
		if (!EnsureColumn(sqldb, "component_sizes", "fixed_pins", "INTEGER NOT NULL DEFAULT 0")) return rollback();
		for (const char *column : {"pin_layout_w", "pin_layout_h"})
			if (!EnsureColumn(sqldb, "component_sizes", column, "REAL NOT NULL DEFAULT 0")) return rollback();
		if (sqlite3_exec(sqldb, "CREATE TABLE IF NOT EXISTS pad_connections("
		                 "owner_a TEXT NOT NULL, pin_a TEXT NOT NULL, owner_b TEXT NOT NULL, pin_b TEXT NOT NULL, "
		                 "PRIMARY KEY(owner_a, pin_a, owner_b, pin_b));",
		                 nullptr, nullptr, nullptr) != SQLITE_OK) return rollback();
		if (!EnsureColumn(sqldb, "pad_connections", "resolved_net", "TEXT NOT NULL DEFAULT ''")) return rollback();
		if (sqlite3_exec(sqldb, "CREATE TABLE IF NOT EXISTS reference_shapes("
		                 "id INTEGER PRIMARY KEY, x REAL NOT NULL, y REAL NOT NULL, width REAL NOT NULL, "
		                 "height REAL NOT NULL, side INTEGER NOT NULL, ellipse INTEGER NOT NULL);",
		                 nullptr, nullptr, nullptr) != SQLITE_OK) return rollback();
	}
	if (schema < 14 && !InitAnnotations()) return rollback();
	if (schema < 15) {
		if (sqlite3_exec(sqldb, "CREATE TABLE IF NOT EXISTS net_colors("
		                 "net TEXT NOT NULL PRIMARY KEY, color INTEGER NOT NULL);",
		                 nullptr, nullptr, nullptr) != SQLITE_OK) return rollback();
	}
	if (schema < 16) {
		if (sqlite3_exec(sqldb, "CREATE TABLE IF NOT EXISTS board_outline_bounds("
		                 "id INTEGER PRIMARY KEY CHECK(id = 1), "
		                 "min_x REAL NOT NULL, min_y REAL NOT NULL, "
		                 "max_x REAL NOT NULL, max_y REAL NOT NULL);",
		                 nullptr, nullptr, nullptr) != SQLITE_OK) return rollback();
	}
	if (sqlite3_exec(sqldb, "PRAGMA user_version=16; RELEASE board_schema;", nullptr, nullptr, nullptr) != SQLITE_OK)
		return rollback();
	initialized = true;
	return true;
}

std::string BoardState::DatabaseFilename(const std::string &filename) {
	std::string sqlfn = filename;
	const auto sep = sqlfn.find_last_of("/\\");
	const auto nameStart = (sep == std::string::npos) ? 0 : sep + 1;
	const auto dot = sqlfn.rfind('.');
	if (dot != std::string::npos && dot > nameStart) sqlfn[dot] = '_';
	return sqlfn + ".sqlite3";
}

bool BoardState::Open(bool create) {
	if (sqldb) {
		if (create && readOnly) {
			SDL_LogError(SDL_LOG_CATEGORY_ERROR, "BoardState database %s is read-only", DatabaseFilename(filename).c_str());
			return false;
		}
		return true;
	}
	const auto sqlfn = DatabaseFilename(filename);
	initialized = false;
	readOnly = false;
	int flags = SQLITE_OPEN_READWRITE;
	if (create) flags |= SQLITE_OPEN_CREATE;

	int r = sqlite3_open_v2(sqlfn.c_str(), sqldb.Out(), flags, nullptr);
	if (r != SQLITE_OK && !create) {
		sqldb.Reset();
		r = sqlite3_open_v2(sqlfn.c_str(), sqldb.Out(), SQLITE_OPEN_READONLY, nullptr);
		if (r == SQLITE_OK) readOnly = true;
	}
	if (r != SQLITE_OK) {
		SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "BoardState database %s could not be opened: %s",
		             sqlfn.c_str(), sqldb ? sqlite3_errmsg(sqldb) : sqlite3_errstr(r));
		sqldb.Reset();
		readOnly = false;
		return false;
	}

	readOnly = readOnly || (sqlite3_db_readonly(sqldb, "main") == 1);
	if (create && readOnly) {
		SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "BoardState database %s is read-only", sqlfn.c_str());
		sqldb.Reset();
		readOnly = false;
		return false;
	}
	if (readOnly) {
		SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Opened BoardState database %s read-only", sqlfn.c_str());
	}

	sqlite3_busy_timeout(sqldb, 5000);
	if (!BoardStateSQLite::Exec(sqldb, "PRAGMA foreign_keys = ON;")) {
		sqldb.Reset();
		readOnly = false;
		return false;
	}
	if (!readOnly) {
		sqlite3_exec(sqldb, "PRAGMA journal_mode = WAL;", nullptr, nullptr, nullptr);
		sqlite3_exec(sqldb, "PRAGMA synchronous = NORMAL;", nullptr, nullptr, nullptr);
	}
	return true;
}

void BoardState::ClearLoadedState() {
	daughterboardOutlines.clear();
	boardOutlineBounds = BoardOutlineBounds{};
	referenceShapes.clear();
	netRenames.clear();
	netMergeSurvivors.clear();
	componentRenames.clear();
	componentICDetails.clear();
	componentSources.clear();
	componentMeasurements.clear();
	revisionComponentMeasurements.clear();
	measurementVersion = 0;
	transistorDetails.clear();
	capacitorDielectrics.clear();
	componentMaxVoltages.clear();
	componentTolerances.clear();
	pinMaxVoltages.clear();
	bomParts.clear();
	componentTypes.clear();
	componentMerges.clear();
	testPadSplits.clear();
	netVoltages.clear();
	netColors.clear();
	revisions.clear();
	activeRevision.clear();
	boardComponentStates.clear();
	revisionComponentStates.clear();
	hiddenComponentsByRevision.clear();
	pinEmpty.clear();
	testPadOutlines.clear();
	legacyTestPadShapes.clear();
	pinDeleted.clear();
	deletedComponents.clear();
	pinRenames.clear();
	pinFunctions.clear();
	componentDatasheets.clear();
	datasheetPinDescriptions.clear();
	componentSizes.clear();
	pinAlignments.clear();
	componentPackages.clear();
	componentOffsets.clear();
	mergedComponentOffsets.clear();
	pinNets.clear();
	revisionPinNets.clear();
	padConnections.clear();
	resolvedPadConnections.clear();
	viewState = ViewState{};
	selectedComponents.clear();
	selectedPin.clear();
	userComponents.clear();
	userBGAs.clear();
	userComponentPins.clear();
}

bool BoardState::Load() {
	Close();
	ClearLoadedState();
	// A board without a sidecar is readable even when the directory is read-only.
	std::error_code error;
	const bool exists = filesystem::exists(filesystem::u8path(DatabaseFilename(filename)), error);
	if (error) return false;
	if (!exists) return true;
	if (!Open(false)) return false;

	auto fail = [this]() {
		Close();
		ClearLoadedState();
		return false;
	};
	auto runQuery = [&](const char *sql, const std::function<void(sqlite3_stmt *)> &onRow) {
		auto stmt = Prepare(sqldb, sql);
		if (!stmt) return false;
		int rc;
		while ((rc = sqlite3_step(stmt.get())) == SQLITE_ROW) onRow(stmt.get());
		if (rc != SQLITE_DONE) {
			SDL_LogError(SDL_LOG_CATEGORY_ERROR, "BoardState SELECT failed (%s): %s", sql, sqlite3_errmsg(sqldb));
			return false;
		}
		return true;
	};

	if (!Init()) return fail();

	if (!runQuery("SELECT component FROM deleted_components;", [&](sqlite3_stmt *row) {
		const auto comp = ColumnText(row, 0);
		if (!comp.empty()) deletedComponents.emplace(comp);
	})) return fail();

	if (!runQuery("SELECT revision, component FROM revision_hidden_components;", [&](sqlite3_stmt *row) {
		const auto revision = ColumnText(row, 0);
		const auto original = ColumnText(row, 1);
		if (!revision.empty() && !original.empty()) hiddenComponentsByRevision[revision].emplace(original);
	})) return fail();

	if (!runQuery("SELECT revision, pin, net FROM revision_pin_nets JOIN board_revisions USING(revision);",
	              [&](sqlite3_stmt *row) {
		const auto revision = ColumnText(row, 0);
		const auto pin = ColumnText(row, 1);
		const auto net = ColumnText(row, 2);
		if (!revision.empty() && !pin.empty()) revisionPinNets[revision][pin] = net;
	})) return fail();

	if (!runQuery("SELECT owner_a, pin_a, owner_b, pin_b, resolved_net FROM pad_connections;",
	              [&](sqlite3_stmt *row) {
		PadIdentity first{ColumnText(row, 0), ColumnText(row, 1)};
		PadIdentity second{ColumnText(row, 2), ColumnText(row, 3)};
		if (first == second) return;
		const auto net = ColumnText(row, 4);
		PadConnection connection{std::min(first, second), std::max(first, second)};
		if (!net.empty()) resolvedPadConnections.emplace(connection, net);
		else padConnections.insert(connection);
	})) return fail();

	if (!runQuery("SELECT type, original, alias FROM renames;", [&](sqlite3_stmt *row) {
		if (sqlite3_column_type(row, 0) == SQLITE_NULL || sqlite3_column_type(row, 1) == SQLITE_NULL ||
		    sqlite3_column_type(row, 2) == SQLITE_NULL) return;
		const auto t = ColumnText(row, 0);
		const auto original = ColumnText(row, 1);
		const auto alias = ColumnText(row, 2);
		if (t == "net") netRenames[original] = alias;
		else if (t == "component") componentRenames[original] = alias;
		else if (t == "pin") pinRenames[original] = alias;
	})) return fail();

	if (!runQuery("SELECT absorbed, survivor FROM net_merge_survivors;", [&](sqlite3_stmt *row) {
		const auto absorbed = ColumnText(row, 0);
		const auto survivor = ColumnText(row, 1);
		if (!absorbed.empty() && !survivor.empty()) netMergeSurvivors[absorbed] = survivor;
	})) return fail();

	if (!runQuery("SELECT component, subtype, r1, r2 FROM transistor_subtypes;", [&](sqlite3_stmt *row) {
		if (sqlite3_column_type(row, 0) == SQLITE_NULL || sqlite3_column_type(row, 1) == SQLITE_NULL) return;
		transistorDetails[ColumnText(row, 0)] = {ColumnText(row, 1), ColumnText(row, 2), ColumnText(row, 3)};
	})) return fail();

	if (!runQuery("SELECT component, dielectric FROM capacitor_dielectrics;", [&](sqlite3_stmt *row) {
		if (sqlite3_column_type(row, 0) == SQLITE_NULL || sqlite3_column_type(row, 1) == SQLITE_NULL) return;
		capacitorDielectrics[ColumnText(row, 0)] = ColumnText(row, 1);
	})) return fail();

	if (!runQuery("SELECT component, volts FROM component_max_voltages;", [&](sqlite3_stmt *row) {
		if (sqlite3_column_type(row, 0) == SQLITE_NULL) return;
		const double volts = sqlite3_column_double(row, 1);
		if (std::isfinite(volts) && volts > 0.0) componentMaxVoltages[ColumnText(row, 0)] = volts;
	})) return fail();

	if (!runQuery("SELECT component, tolerance FROM component_tolerances;", [&](sqlite3_stmt *row) {
		if (sqlite3_column_type(row, 0) == SQLITE_NULL || sqlite3_column_type(row, 1) == SQLITE_NULL) return;
		componentTolerances[ColumnText(row, 0)] = ColumnText(row, 1);
	})) return fail();

	if (!runQuery("SELECT component, number, volts FROM pin_max_voltages;", [&](sqlite3_stmt *row) {
		if (sqlite3_column_type(row, 0) == SQLITE_NULL || sqlite3_column_type(row, 1) == SQLITE_NULL) return;
		const double volts = sqlite3_column_double(row, 2);
		if (std::isfinite(volts) && volts > 0.0) pinMaxVoltages[{ColumnText(row, 0), ColumnText(row, 1)}] = volts;
	})) return fail();

	if (!runQuery("SELECT component, name, top_mark FROM component_ic_details;", [&](sqlite3_stmt *row) {
		if (sqlite3_column_type(row, 0) == SQLITE_NULL) return;
		componentICDetails[ColumnText(row, 0)] = {ColumnText(row, 1), ColumnText(row, 2)};
	})) return fail();

	if (!runQuery("SELECT component, manufacturer, part_number FROM component_sources;", [&](sqlite3_stmt *row) {
		if (sqlite3_column_type(row, 0) == SQLITE_NULL) return;
		componentSources[ColumnText(row, 0)] = {ColumnText(row, 1), ColumnText(row, 2)};
	})) return fail();

	if (!runQuery("SELECT component, value FROM measurements;", [&](sqlite3_stmt *row) {
		if (sqlite3_column_type(row, 0) == SQLITE_NULL || sqlite3_column_type(row, 1) == SQLITE_NULL) return;
		componentMeasurements[ColumnText(row, 0)] = ColumnText(row, 1);
	})) return fail();

	if (!runQuery("SELECT component, type FROM component_types;", [&](sqlite3_stmt *row) {
		if (sqlite3_column_type(row, 0) == SQLITE_NULL) return;
		const int t = sqlite3_column_int(row, 1);
		if (t >= 0 && t < kComponentTypeCount) componentTypes[ColumnText(row, 0)] = static_cast<EComponentType>(t);
	})) return fail();

	if (!runQuery("SELECT survivor, absorbed, dx, dy, angle, mirrored FROM component_merges;", [&](sqlite3_stmt *row) {
		if (sqlite3_column_type(row, 0) == SQLITE_NULL || sqlite3_column_type(row, 1) == SQLITE_NULL) return;
		const auto survivor = ColumnText(row, 0);
		const auto absorbed = ColumnText(row, 1);
		componentMerges.emplace_back(survivor, absorbed);
		auto &pose = mergedComponentOffsets[survivor];
		pose.dx = float(sqlite3_column_double(row, 2));
		pose.dy = float(sqlite3_column_double(row, 3));
		pose.angle = float(sqlite3_column_double(row, 4));
		pose.mirrored = sqlite3_column_int(row, 5) != 0;
	})) return fail();

	if (!runQuery("SELECT source, detached, pin, x, y, radius, retained_x, retained_y FROM test_pad_splits;",
	              [&](sqlite3_stmt *row) {
		if (sqlite3_column_type(row, 0) == SQLITE_NULL || sqlite3_column_type(row, 1) == SQLITE_NULL ||
		    sqlite3_column_type(row, 2) == SQLITE_NULL) return;
		TestPadSplit split{ColumnText(row, 0), ColumnText(row, 1), ColumnText(row, 2),
		                   float(sqlite3_column_double(row, 3)), float(sqlite3_column_double(row, 4)),
		                   float(sqlite3_column_double(row, 5)), float(sqlite3_column_double(row, 6)),
		                   float(sqlite3_column_double(row, 7))};
		testPadSplits.emplace(split.source, std::move(split));
	})) return fail();

	if (!runQuery("SELECT net, expected, actual FROM net_voltages;", [&](sqlite3_stmt *row) {
		if (sqlite3_column_type(row, 0) == SQLITE_NULL) return;
		NetVoltageEntry ve;
		if (sqlite3_column_type(row, 1) != SQLITE_NULL) {
			const float expected = static_cast<float>(sqlite3_column_double(row, 1));
			if (std::isfinite(expected)) { ve.expected = expected; ve.has_expected = true; }
		}
		if (sqlite3_column_type(row, 2) != SQLITE_NULL) {
			const float actual = static_cast<float>(sqlite3_column_double(row, 2));
			if (std::isfinite(actual)) { ve.actual = actual; ve.has_actual = true; }
		}
		if (ve.has_expected || ve.has_actual) netVoltages[ColumnText(row, 0)] = ve;
	})) return fail();

	if (TableExists(sqldb, "net_colors")) {
		if (!runQuery("SELECT net, color FROM net_colors;", [&](sqlite3_stmt *row) {
			if (sqlite3_column_type(row, 0) == SQLITE_NULL || sqlite3_column_type(row, 1) == SQLITE_NULL) return;
			const auto net = ColumnText(row, 0);
			const uint32_t color = static_cast<uint32_t>(sqlite3_column_int64(row, 1));
			if (!net.empty() && color != 0u) netColors[net] = color;
		})) return fail();
	}

	if (TableExists(sqldb, "board_outline_bounds")) {
		if (!runQuery("SELECT min_x, min_y, max_x, max_y FROM board_outline_bounds WHERE id=1;", [&](sqlite3_stmt *row) {
			BoardOutlineBounds bounds;
			bounds.valid = true;
			bounds.minX = static_cast<float>(sqlite3_column_double(row, 0));
			bounds.minY = static_cast<float>(sqlite3_column_double(row, 1));
			bounds.maxX = static_cast<float>(sqlite3_column_double(row, 2));
			bounds.maxY = static_cast<float>(sqlite3_column_double(row, 3));
			if (bounds.IsValid()) boardOutlineBounds = bounds;
		})) return fail();
	}

	if (!runQuery("SELECT component, state FROM component_empty;", [&](sqlite3_stmt *row) {
		if (sqlite3_column_type(row, 0) == SQLITE_NULL) return;
		const int state = sqlite3_column_int(row, 1);
		if (state == kRevisionEmpty || state == COPPER_BYPASSED) boardComponentStates[ColumnText(row, 0)] = state;
	})) return fail();

	if (!runQuery("SELECT revision FROM board_revisions ORDER BY revision;", [&](sqlite3_stmt *row) {
		if (sqlite3_column_type(row, 0) != SQLITE_NULL) revisions.push_back(ColumnText(row, 0));
	})) return fail();

	if (!runQuery("SELECT revision FROM active_revision WHERE id=1;", [&](sqlite3_stmt *row) {
		if (sqlite3_column_type(row, 0) != SQLITE_NULL) activeRevision = ColumnText(row, 0);
	})) return fail();

	if (!runQuery("SELECT revision, component, state FROM revision_component_states;", [&](sqlite3_stmt *row) {
		if (sqlite3_column_type(row, 0) == SQLITE_NULL || sqlite3_column_type(row, 1) == SQLITE_NULL) return;
		const int state = sqlite3_column_int(row, 2);
		if (state >= kRevisionPopulated && state <= COPPER_BYPASSED)
			revisionComponentStates[RevisionComponentKey(ColumnText(row, 0), ColumnText(row, 1))] = state;
	})) return fail();

	if (!runQuery("SELECT revision, component, value FROM revision_component_measurements "
	              "JOIN board_revisions USING(revision);", [&](sqlite3_stmt *row) {
		if (sqlite3_column_type(row, 0) == SQLITE_NULL || sqlite3_column_type(row, 1) == SQLITE_NULL ||
		    sqlite3_column_type(row, 2) == SQLITE_NULL) return;
		const auto value = ColumnText(row, 2);
		if (!value.empty()) revisionComponentMeasurements[ColumnText(row, 0)][ColumnText(row, 1)] = value;
	})) return fail();

	if (!runQuery("SELECT pin FROM pin_empty;", [&](sqlite3_stmt *row) {
		if (sqlite3_column_type(row, 0) != SQLITE_NULL) pinEmpty.insert(ColumnText(row, 0));
	})) return fail();

	if (!runQuery("SELECT component, shape, 0 FROM test_pad_outlines"
	              " UNION ALL SELECT pin, shape, 1 FROM test_pad_shapes;", [&](sqlite3_stmt *row) {
		if (sqlite3_column_type(row, 0) == SQLITE_NULL) return;
		const int shape = sqlite3_column_int(row, 1);
		if (shape != kTestPadOutlineCircle && shape != kTestPadOutlineSquare) return;
		auto &shapes = sqlite3_column_int(row, 2) ? legacyTestPadShapes : testPadOutlines;
		shapes[ColumnText(row, 0)] = static_cast<TestPadOutline>(shape);
	})) return fail();

	if (!runQuery("SELECT pin FROM pin_deleted;", [&](sqlite3_stmt *row) {
		if (sqlite3_column_type(row, 0) != SQLITE_NULL) pinDeleted.insert(ColumnText(row, 0));
	})) return fail();

	if (!runQuery("SELECT component, dx, dy, angle, mirrored FROM component_offsets;", [&](sqlite3_stmt *row) {
		if (sqlite3_column_type(row, 0) == SQLITE_NULL) return;
		ComponentOffset off;
		off.dx       = static_cast<float>(sqlite3_column_double(row, 1));
		off.dy       = static_cast<float>(sqlite3_column_double(row, 2));
		off.angle    = static_cast<float>(sqlite3_column_double(row, 3));
		off.mirrored = sqlite3_column_int(row, 4) != 0;
		componentOffsets[ColumnText(row, 0)] = off;
	})) return fail();

	if (!runQuery("SELECT component, w, h, outline_only, pin_scale, fixed_pins, pin_layout_w, pin_layout_h FROM component_sizes;",
	              [&](sqlite3_stmt *row) {
		if (sqlite3_column_type(row, 0) == SQLITE_NULL) return;
		auto &size = componentSizes[ColumnText(row, 0)];
		size.w           = static_cast<float>(sqlite3_column_double(row, 1));
		size.h           = static_cast<float>(sqlite3_column_double(row, 2));
		size.outlineOnly = sqlite3_column_int(row, 3) != 0;
		size.pinScale    = static_cast<float>(sqlite3_column_double(row, 4));
		size.fixedPins   = sqlite3_column_int(row, 5) != 0;
		size.pinLayoutW  = static_cast<float>(sqlite3_column_double(row, 6));
		size.pinLayoutH  = static_cast<float>(sqlite3_column_double(row, 7));
	})) return fail();

	if (!runQuery("SELECT component, pin, edge, u, v, radius FROM aligned_pin_edges WHERE edge BETWEEN 0 AND 4;",
	              [&](sqlite3_stmt *row) {
		if (sqlite3_column_type(row, 0) == SQLITE_NULL || sqlite3_column_type(row, 1) == SQLITE_NULL) return;
		auto &pad = pinAlignments[ColumnText(row, 0)][ColumnText(row, 1)];
		pad.edge   = sqlite3_column_int(row, 2);
		pad.u      = static_cast<float>(sqlite3_column_double(row, 3));
		pad.v      = static_cast<float>(sqlite3_column_double(row, 4));
		pad.radius = static_cast<float>(sqlite3_column_double(row, 5));
	})) return fail();

	if (!runQuery("SELECT component, package FROM component_packages;", [&](sqlite3_stmt *row) {
		if (sqlite3_column_type(row, 0) == SQLITE_NULL || sqlite3_column_type(row, 1) == SQLITE_NULL) return;
		componentPackages[ColumnText(row, 0)] = ColumnText(row, 1);
	})) return fail();

	if (!runQuery("SELECT pin, net FROM pin_nets;", [&](sqlite3_stmt *row) {
		if (sqlite3_column_type(row, 0) == SQLITE_NULL || sqlite3_column_type(row, 1) == SQLITE_NULL) return;
		pinNets[ColumnText(row, 0)] = ColumnText(row, 1);
	})) return fail();

	if (!runQuery("SELECT pin, function FROM pin_functions;", [&](sqlite3_stmt *row) {
		if (sqlite3_column_type(row, 0) == SQLITE_NULL || sqlite3_column_type(row, 1) == SQLITE_NULL) return;
		pinFunctions[ColumnText(row, 0)] = ColumnText(row, 1);
	})) return fail();

	if (!runQuery("SELECT component, path FROM component_datasheets;", [&](sqlite3_stmt *row) {
		if (sqlite3_column_type(row, 0) == SQLITE_NULL || sqlite3_column_type(row, 1) == SQLITE_NULL) return;
		componentDatasheets[ColumnText(row, 0)] = ColumnText(row, 1);
	})) return fail();

	if (!runQuery("SELECT pin, description FROM datasheet_pin_descriptions;", [&](sqlite3_stmt *row) {
		if (sqlite3_column_type(row, 0) == SQLITE_NULL || sqlite3_column_type(row, 1) == SQLITE_NULL) return;
		datasheetPinDescriptions[ColumnText(row, 0)] = ColumnText(row, 1);
	})) return fail();

	if (!runQuery("SELECT name, x, y, w, h, side, revision FROM user_components;", [&](sqlite3_stmt *row) {
		if (sqlite3_column_type(row, 0) == SQLITE_NULL) return;
		UserComponent uc;
		uc.name     = ColumnText(row, 0);
		uc.x        = static_cast<float>(sqlite3_column_double(row, 1));
		uc.y        = static_cast<float>(sqlite3_column_double(row, 2));
		uc.w        = static_cast<float>(sqlite3_column_double(row, 3));
		uc.h        = static_cast<float>(sqlite3_column_double(row, 4));
		uc.side     = sqlite3_column_int(row, 5);
		uc.revision = ColumnText(row, 6);
		userComponents.push_back(std::move(uc));
	})) return fail();

	if (!runQuery("SELECT name, x, y, rows, cols, pitch, ball_d, side, padding, revision FROM user_bga;",
	              [&](sqlite3_stmt *row) {
		if (sqlite3_column_type(row, 0) == SQLITE_NULL) return;
		UserBGA bga;
		bga.name     = ColumnText(row, 0);
		bga.x        = static_cast<float>(sqlite3_column_double(row, 1));
		bga.y        = static_cast<float>(sqlite3_column_double(row, 2));
		bga.rows     = sqlite3_column_int(row, 3);
		bga.cols     = sqlite3_column_int(row, 4);
		bga.pitch    = static_cast<float>(sqlite3_column_double(row, 5));
		bga.ball_d   = static_cast<float>(sqlite3_column_double(row, 6));
		bga.side     = sqlite3_column_int(row, 7);
		bga.padding  = static_cast<float>(sqlite3_column_double(row, 8));
		bga.revision = ColumnText(row, 9);
		userBGAs.push_back(std::move(bga));
	})) return fail();

	if (!runQuery("SELECT comp, number, x, y, diameter FROM user_component_pins;", [&](sqlite3_stmt *row) {
		if (sqlite3_column_type(row, 0) == SQLITE_NULL || sqlite3_column_type(row, 1) == SQLITE_NULL) return;
		UserComponentPin p;
		p.comp_name = ColumnText(row, 0);
		p.number    = ColumnText(row, 1);
		p.x         = static_cast<float>(sqlite3_column_double(row, 2));
		p.y         = static_cast<float>(sqlite3_column_double(row, 3));
		p.diameter  = static_cast<float>(sqlite3_column_double(row, 4));
		userComponentPins.push_back(std::move(p));
	})) return fail();

	if (!runQuery("SELECT scale, dx, dy, rotation, side FROM view_state WHERE id=1;", [&](sqlite3_stmt *row) {
		viewState.valid    = true;
		viewState.scale    = static_cast<float>(sqlite3_column_double(row, 0));
		viewState.dx       = static_cast<float>(sqlite3_column_double(row, 1));
		viewState.dy       = static_cast<float>(sqlite3_column_double(row, 2));
		viewState.rotation = sqlite3_column_int(row, 3);
		viewState.side     = sqlite3_column_int(row, 4);
	})) return fail();

	if (!runQuery("SELECT component FROM selected_components;", [&](sqlite3_stmt *row) {
		if (sqlite3_column_type(row, 0) != SQLITE_NULL) selectedComponents.insert(ColumnText(row, 0));
	})) return fail();

	if (!runQuery("SELECT pin FROM selected_pin WHERE id=1;", [&](sqlite3_stmt *row) {
		if (sqlite3_column_type(row, 0) != SQLITE_NULL) selectedPin = ColumnText(row, 0);
	})) return fail();

	if (!LoadBOM() || !LoadDaughterboardOutlines() || !LoadReferenceShapes()) return fail();
	return true;
}


bool BoardState::Close() {
	initialized = false;
	readOnly = false;
	return sqldb.Reset();
}

