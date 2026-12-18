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

constexpr int kCurrentSchemaVersion = 14;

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
		if (schema == 13) {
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
	if (sqlite3_exec(sqldb, "PRAGMA user_version=14; RELEASE board_schema;", nullptr, nullptr, nullptr) != SQLITE_OK)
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

bool BoardState::LoadDaughterboardOutlines() {
	sqlite3_stmt *stmt = nullptr;
	if (sqlite3_prepare_v2(sqldb, "SELECT id, vertices FROM daughterboard_outlines;", -1, &stmt, nullptr) != SQLITE_OK)
		return false;
	int result;
	while ((result = sqlite3_step(stmt)) == SQLITE_ROW) {
		const auto *text = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 1));
		if (!text) continue;
		std::istringstream data(text);
		data.imbue(std::locale::classic());
		DaughterboardOutline outline;
		while (!data.eof() && data >> std::ws && !data.eof()) {
			OutlineVertex vertex;
			if (!(data >> vertex.x >> vertex.y) || !std::isfinite(vertex.x) || !std::isfinite(vertex.y)) {
				data.setstate(std::ios::failbit);
				break;
			}
			outline.push_back(vertex);
		}
		if (!data.fail() && outline.size() >= 3)
			daughterboardOutlines.emplace(sqlite3_column_int64(stmt, 0), std::move(outline));
	}
	sqlite3_finalize(stmt);
	return result == SQLITE_DONE;
}

bool BoardState::SaveDaughterboardOutline(int64_t &id, const DaughterboardOutline &outline) {
	if (outline.size() < 3) return false;
	std::ostringstream data;
	data.imbue(std::locale::classic());
	data << std::setprecision(std::numeric_limits<float>::max_digits10);
	for (const auto &vertex : outline) {
		if (!std::isfinite(vertex.x) || !std::isfinite(vertex.y)) return false;
		data << vertex.x << ' ' << vertex.y << ' ';
	}
	if ((!sqldb && !Open(true)) || !Init()) return false;

	sqlite3_stmt *stmt = nullptr;
	if (sqlite3_prepare_v2(sqldb, "INSERT OR REPLACE INTO daughterboard_outlines(id, vertices) VALUES(?, ?);",
	                       -1, &stmt, nullptr) != SQLITE_OK) return false;
	const auto vertices = data.str();
	const int bindId = id ? sqlite3_bind_int64(stmt, 1, id) : sqlite3_bind_null(stmt, 1);
	const bool saved = bindId == SQLITE_OK &&
	    sqlite3_bind_text(stmt, 2, vertices.c_str(), -1, SQLITE_TRANSIENT) == SQLITE_OK &&
	    sqlite3_step(stmt) == SQLITE_DONE;
	sqlite3_finalize(stmt);
	if (!saved) return false;
	if (!id) id = sqlite3_last_insert_rowid(sqldb);
	daughterboardOutlines[id] = outline;
	return true;
}

bool BoardState::DeleteDaughterboardOutline(int64_t id) {
	if (!sqldb) return false;
	sqlite3_stmt *stmt = nullptr;
	if (sqlite3_prepare_v2(sqldb, "DELETE FROM daughterboard_outlines WHERE id = ?;", -1, &stmt, nullptr) != SQLITE_OK)
		return false;
	const bool deleted = sqlite3_bind_int64(stmt, 1, id) == SQLITE_OK && sqlite3_step(stmt) == SQLITE_DONE;
	sqlite3_finalize(stmt);
	if (!deleted) return false;
	daughterboardOutlines.erase(id);
	return true;
}

bool BoardState::Close() {
	initialized = false;
	readOnly = false;
	return sqldb.Reset();
}

std::string BoardState::RevisionComponentKey(const std::string &revision, const std::string &component) {
	return revision + "\x1f" + component;
}

bool BoardState::AddRevision(const std::string &revision) {
	if (revision.empty() || (!sqldb && !Open(true)) || !Init()) return false;
	sqlite3_stmt *stmt;
	if (sqlite3_prepare_v2(sqldb, "INSERT OR IGNORE INTO board_revisions(revision) VALUES(?);", -1, &stmt, nullptr) != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, revision.c_str(), -1, SQLITE_TRANSIENT);
	int r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r != SQLITE_DONE) return false;
	if (std::find(revisions.begin(), revisions.end(), revision) == revisions.end()) revisions.push_back(revision);
	std::sort(revisions.begin(), revisions.end());
	return true;
}

bool BoardState::RemoveRevision(std::string revision) {
	if (!sqldb || revision.empty()) return false;
	if (sqlite3_exec(sqldb, "SAVEPOINT remove_revision;", nullptr, nullptr, nullptr) != SQLITE_OK) return false;
	auto rollback = [this]() {
		sqlite3_exec(sqldb, "ROLLBACK TO remove_revision; RELEASE remove_revision;", nullptr, nullptr, nullptr);
		return false;
	};
	const char *queries[] = {
	    "DELETE FROM board_revisions WHERE revision=?;",
	    "DELETE FROM revision_component_states WHERE revision=?;",
	    "DELETE FROM revision_hidden_components WHERE revision=?;",
	    "DELETE FROM revision_component_measurements WHERE revision=?;",
	    "DELETE FROM revision_pin_nets WHERE revision=?;",
	    "DELETE FROM active_revision WHERE revision=?;",
	    // Keep geometry from deleted revisions as board-wide additions.
	    "UPDATE user_components SET revision='' WHERE revision=?;",
	    "UPDATE user_bga SET revision='' WHERE revision=?;"
	};
	for (const char *query : queries) {
		sqlite3_stmt *stmt;
		if (sqlite3_prepare_v2(sqldb, query, -1, &stmt, nullptr) != SQLITE_OK) return rollback();
		int r = sqlite3_bind_text(stmt, 1, revision.c_str(), -1, SQLITE_TRANSIENT);
		if (r == SQLITE_OK) r = sqlite3_step(stmt);
		sqlite3_finalize(stmt);
		if (r != SQLITE_DONE) return rollback();
	}
	if (sqlite3_exec(sqldb, "RELEASE remove_revision;", nullptr, nullptr, nullptr) != SQLITE_OK) return rollback();
	for (auto &uc : userComponents) if (uc.revision == revision) uc.revision.clear();
	for (auto &bga : userBGAs) if (bga.revision == revision) bga.revision.clear();
	if (activeRevision == revision) activeRevision.clear();
	revisions.erase(std::remove(revisions.begin(), revisions.end(), revision), revisions.end());
	revisionComponentMeasurements.erase(revision);
	revisionPinNets.erase(revision);
	hiddenComponentsByRevision.erase(revision);
	++measurementVersion;
	const std::string prefix = revision + "\x1f";
	for (auto it = revisionComponentStates.begin(); it != revisionComponentStates.end();) {
		if (it->first.compare(0, prefix.size(), prefix) == 0) it = revisionComponentStates.erase(it);
		else ++it;
	}
	return true;
}

bool BoardState::IsComponentPresentInActiveRevision(const std::string &original, const std::string &componentRevision) const {
	return activeRevision.empty() || ((componentRevision.empty() || componentRevision == activeRevision) &&
	       GetRevisionComponentState(activeRevision, original) != kRevisionAbsent);
}

bool BoardState::IsComponentHidden(const std::string &original) const {
	return IsComponentHidden(original, activeRevision);
}

bool BoardState::IsComponentHidden(const std::string &original, const std::string &revision) const {
	auto parts = hiddenComponentsByRevision.find(revision);
	return parts != hiddenComponentsByRevision.end() && parts->second.count(original);
}

bool BoardState::VisibleComponentIsRevisionOnly(const std::string &original, const std::string &componentRevision) const {
	if (activeRevision.empty()) return false;
	if (!componentRevision.empty()) return componentRevision == activeRevision;
	if (revisions.size() < 2) return false;

	for (const auto &revision : revisions) {
		if (revision == activeRevision) continue;
		if (IsComponentHidden(original, revision)) continue;
		if (GetRevisionComponentState(revision, original) != kRevisionAbsent) return false;
	}
	return true;
}

bool BoardState::SetComponentHidden(const std::string &revision, const std::string &original, bool hidden) {
	return SetComponentHidden(original, {{revision, hidden}});
}

bool BoardState::SetComponentHidden(const std::string &original, const std::map<std::string, bool> &changes) {
	if (original.empty() || (!sqldb && !Open(true)) || !Init()) return false;
	for (const auto &change : changes) {
		if (std::find(revisions.begin(), revisions.end(), change.first) == revisions.end()) return false;
	}
	if (sqlite3_exec(sqldb, "SAVEPOINT component_visibility;", nullptr, nullptr, nullptr) != SQLITE_OK) return false;
	auto rollback = [this]() {
		sqlite3_exec(sqldb, "ROLLBACK TO component_visibility; RELEASE component_visibility;", nullptr, nullptr, nullptr);
		return false;
	};
	for (const auto &change : changes) {
		const char *sql = change.second ? "INSERT OR IGNORE INTO revision_hidden_components(revision, component) VALUES(?, ?);"
		                                : "DELETE FROM revision_hidden_components WHERE revision=? AND component=?;";
		sqlite3_stmt *stmt = nullptr;
		int result = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
		if (result == SQLITE_OK) result = sqlite3_bind_text(stmt, 1, change.first.c_str(), -1, SQLITE_TRANSIENT);
		if (result == SQLITE_OK) result = sqlite3_bind_text(stmt, 2, original.c_str(), -1, SQLITE_TRANSIENT);
		if (result == SQLITE_OK) result = sqlite3_step(stmt);
		sqlite3_finalize(stmt);
		if (result != SQLITE_DONE) return rollback();
	}
	if (sqlite3_exec(sqldb, "RELEASE component_visibility;", nullptr, nullptr, nullptr) != SQLITE_OK) return rollback();
	for (const auto &change : changes) {
		if (change.second) hiddenComponentsByRevision[change.first].insert(original);
		else hiddenComponentsByRevision[change.first].erase(original);
	}
	return true;
}

bool BoardState::SetActiveRevision(const std::string &revision) {
	if ((!revision.empty() && std::find(revisions.begin(), revisions.end(), revision) == revisions.end()) ||
	    (!sqldb && !Open(true)) || !Init()) return false;
	if (revision.empty()) {
		if (sqlite3_exec(sqldb, "DELETE FROM active_revision WHERE id=1;", nullptr, 0, nullptr) != SQLITE_OK) return false;
	} else {
		sqlite3_stmt *stmt;
		if (sqlite3_prepare_v2(sqldb, "INSERT OR REPLACE INTO active_revision(id, revision) VALUES(1, ?);", -1, &stmt, nullptr) != SQLITE_OK) return false;
		sqlite3_bind_text(stmt, 1, revision.c_str(), -1, SQLITE_TRANSIENT);
		int r = sqlite3_step(stmt);
		sqlite3_finalize(stmt);
		if (r != SQLITE_DONE) return false;
	}
	activeRevision = revision;
	return true;
}

bool BoardState::SetRevisionComponentState(const std::string &revision, const std::string &component, int state) {
	if (revision.empty() || component.empty() || state < kRevisionPopulated || state > COPPER_BYPASSED ||
	    (!sqldb && !Open(true)) || !Init()) return false;
	sqlite3_stmt *stmt;
	if (sqlite3_prepare_v2(sqldb,
	                       "INSERT OR REPLACE INTO revision_component_states(revision, component, state) VALUES(?, ?, ?);",
	                       -1, &stmt, nullptr) != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, revision.c_str(), -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 2, component.c_str(), -1, SQLITE_TRANSIENT);
	sqlite3_bind_int(stmt, 3, state);
	int r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r == SQLITE_DONE) {
		revisionComponentStates[RevisionComponentKey(revision, component)] = state;
		return true;
	}
	return false;
}

bool BoardState::RemoveRevisionComponentState(const std::string &revision, const std::string &component) {
	if (!sqldb) return false;
	sqlite3_stmt *stmt;
	if (sqlite3_prepare_v2(sqldb, "DELETE FROM revision_component_states WHERE revision=? AND component=?;", -1, &stmt, nullptr) != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, revision.c_str(), -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 2, component.c_str(), -1, SQLITE_TRANSIENT);
	int r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r == SQLITE_DONE) {
		revisionComponentStates.erase(RevisionComponentKey(revision, component));
		return true;
	}
	return false;
}

int BoardState::GetRevisionComponentState(const std::string &revision, const std::string &component) const {
	auto it = revisionComponentStates.find(RevisionComponentKey(revision, component));
	return it == revisionComponentStates.end() ? kRevisionDefault : it->second;
}

bool BoardState::SaveNetRename(const std::string &original, const std::string &alias, const NetMergeChanges &merges) {
	if ((!sqldb && !Open(true)) || !Init()) return false;
	if (sqlite3_exec(sqldb, "SAVEPOINT net_rename;", nullptr, nullptr, nullptr) != SQLITE_OK) return false;
	auto found = netRenames.find(original);
	const std::string previous = found == netRenames.end() ? "" : found->second;
	bool saved = alias.empty() ? RemoveNetRename(original) : SetNetRename(original, alias);
	for (const auto &merge : merges) {
		if (!saved) break;
		const char *sql = merge.second.empty() ? "DELETE FROM net_merge_survivors WHERE absorbed=?;"
		    : "INSERT OR REPLACE INTO net_merge_survivors(absorbed, survivor) VALUES(?, ?);";
		sqlite3_stmt *stmt = nullptr;
		saved = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr) == SQLITE_OK &&
		        sqlite3_bind_text(stmt, 1, merge.first.c_str(), -1, SQLITE_TRANSIENT) == SQLITE_OK &&
		        (merge.second.empty() || sqlite3_bind_text(stmt, 2, merge.second.c_str(), -1, SQLITE_TRANSIENT) == SQLITE_OK) &&
		        sqlite3_step(stmt) == SQLITE_DONE;
		sqlite3_finalize(stmt);
	}
	if (!saved || sqlite3_exec(sqldb, "RELEASE net_rename;", nullptr, nullptr, nullptr) != SQLITE_OK) {
		sqlite3_exec(sqldb, "ROLLBACK TO net_rename; RELEASE net_rename;", nullptr, nullptr, nullptr);
		if (previous.empty()) netRenames.erase(original);
		else netRenames[original] = previous;
		return false;
	}
	for (const auto &merge : merges) {
		if (merge.second.empty()) netMergeSurvivors.erase(merge.first);
		else netMergeSurvivors[merge.first] = merge.second;
	}
	return true;
}

bool BoardState::SetNetRename(const std::string &original, const std::string &alias) {
	if (!sqldb && !Open(true)) return false;
	if (!Init()) return false;

	static const char sql[] =
	    "INSERT OR REPLACE INTO renames(type, original, alias) VALUES('net', ?, ?);";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;

	sqlite3_bind_text(stmt, 1, original.c_str(), -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 2, alias.c_str(), -1, SQLITE_TRANSIENT);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);

	if (r == SQLITE_DONE) {
		netRenames[original] = alias;
		return true;
	}
	return false;
}

bool BoardState::SetComponentRename(const std::string &original, const std::string &alias) {
	if (!sqldb && !Open(true)) return false;
	if (!Init()) return false;

	static const char sql[] =
	    "INSERT OR REPLACE INTO renames(type, original, alias) VALUES('component', ?, ?);";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;

	sqlite3_bind_text(stmt, 1, original.c_str(), -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 2, alias.c_str(), -1, SQLITE_TRANSIENT);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);

	if (r == SQLITE_DONE) {
		componentRenames[original] = alias;
		return true;
	}
	return false;
}

bool BoardState::RemoveNetRename(const std::string &original) {
	if (!sqldb) return false;
	static const char sql[] = "DELETE FROM renames WHERE type='net' AND original=?;";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, original.c_str(), -1, SQLITE_TRANSIENT);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r == SQLITE_DONE) {
		netRenames.erase(original);
		return true;
	}
	return false;
}

bool BoardState::RemoveComponentRename(const std::string &original) {
	if (!sqldb) return false;
	static const char sql[] = "DELETE FROM renames WHERE type='component' AND original=?;";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, original.c_str(), -1, SQLITE_TRANSIENT);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r == SQLITE_DONE) {
		componentRenames.erase(original);
		return true;
	}
	return false;
}

bool BoardState::SetComponentMeasurement(const std::string &original, const std::string &value) {
	if (value.empty()) return RemoveComponentMeasurement(original);
	if (!sqldb && !Open(true)) return false;
	if (!Init()) return false;

	static const char sql[] = "INSERT OR REPLACE INTO measurements(component, value) VALUES(?, ?);";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;

	sqlite3_bind_text(stmt, 1, original.c_str(), -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 2, value.c_str(), -1, SQLITE_TRANSIENT);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);

	if (r == SQLITE_DONE) {
		componentMeasurements[original] = value;
		++measurementVersion;
		return true;
	}
	return false;
}

bool BoardState::RemoveComponentMeasurement(const std::string &original) {
	if (!sqldb) return false;
	static const char sql[] = "DELETE FROM measurements WHERE component=?;";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, original.c_str(), -1, SQLITE_TRANSIENT);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r == SQLITE_DONE) {
		componentMeasurements.erase(original);
		++measurementVersion;
		return true;
	}
	return false;
}

bool BoardState::SetComponentMeasurement(const std::string &original, const std::string &value,
                                         const std::string &revision) {
	if (revision.empty()) return SetComponentMeasurement(original, value);
	if (original.empty() || std::find(revisions.begin(), revisions.end(), revision) == revisions.end()) return false;
	if (!EnsureDatabase(true)) return false;

	const char *sql = value.empty()
	    ? "DELETE FROM revision_component_measurements WHERE revision=?1 AND component=?2;"
	    : "INSERT OR REPLACE INTO revision_component_measurements(revision, component, value) "
	      "SELECT revision, ?2, ?3 FROM board_revisions WHERE revision=?1;";
	auto stmt = Prepare(sqldb, sql);
	if (!stmt) return false;
	bool ok = BindText(stmt.get(), 1, revision) && BindText(stmt.get(), 2, original);
	if (ok && !value.empty()) ok = BindText(stmt.get(), 3, value);
	ok = ok && sqlite3_step(stmt.get()) == SQLITE_DONE;
	stmt.reset();
	if (!ok || (!value.empty() && sqlite3_changes(sqldb) == 0)) return false;

	if (value.empty()) {
		auto scoped = revisionComponentMeasurements.find(revision);
		if (scoped != revisionComponentMeasurements.end()) scoped->second.erase(original);
	} else {
		revisionComponentMeasurements[revision][original] = value;
	}
	++measurementVersion;
	return true;
}

const std::string &BoardState::GetAssignedComponentMeasurement(const std::string &original,
                                                              const std::string &revision) const {
	static const std::string empty;
	if (revision.empty()) {
		auto value = componentMeasurements.find(original);
		return value == componentMeasurements.end() ? empty : value->second;
	}
	auto scoped = revisionComponentMeasurements.find(revision);
	if (scoped == revisionComponentMeasurements.end()) return empty;
	auto value = scoped->second.find(original);
	return value == scoped->second.end() ? empty : value->second;
}

const std::string &BoardState::GetComponentMeasurement(const std::string &original) const {
	const auto &value = GetAssignedComponentMeasurement(original, activeRevision);
	return !activeRevision.empty() && value.empty() ? GetAssignedComponentMeasurement(original, "") : value;
}

const char BoardState::TransistorDetails::kPreBiasedBJT[] = "Pre-biased BJT";
const char BoardState::TransistorDetails::kPreBiasedBJTNPN[] = "PBBJTNPN";
const char BoardState::TransistorDetails::kPreBiasedBJTPNP[] = "PBBJTPNP";

static const char *PreBiasedBJTLabel(const std::string &subtype) {
	using Details = BoardState::TransistorDetails;
	static const struct { const char *code; const char *label; } subtypes[] = {
	    {Details::kPreBiasedBJTNPN, "Pre-biased NPN"},
	    {Details::kPreBiasedBJTPNP, "Pre-biased PNP"},
	    {"PBBJT", Details::kPreBiasedBJT},
	};
	for (const auto &entry : subtypes) {
		if (SDL_strcasecmp(subtype.c_str(), entry.code) == 0 || SDL_strcasecmp(subtype.c_str(), entry.label) == 0)
			return entry.label;
	}
	return nullptr;
}

bool BoardState::TransistorDetails::IsPreBiasedBJT() const {
	return PreBiasedBJTLabel(subtype) != nullptr;
}

const char *BoardState::TransistorDetails::SubtypeLabel() const {
	const char *label = PreBiasedBJTLabel(subtype);
	return label ? label : subtype.c_str();
}

BoardState::TransistorDetails BoardState::GetTransistorDetails(const std::string &original) const {
	auto it = transistorDetails.find(original);
	return it == transistorDetails.end() ? TransistorDetails{} : it->second;
}

bool BoardState::SetTransistorDetails(const std::string &original, const TransistorDetails &details) {
	if (!sqldb && (!Open(true) || !Init())) return false;
	const bool clear = details.subtype.empty();
	const bool hasBiasResistors = details.IsPreBiasedBJT();
	const char *sql = clear
	    ? "DELETE FROM transistor_subtypes WHERE component=?;"
	    : "INSERT OR REPLACE INTO transistor_subtypes(component, subtype, r1, r2) VALUES(?, ?, ?, ?);";
	sqlite3_stmt *stmt;
	if (sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
	int result = sqlite3_bind_text(stmt, 1, original.c_str(), -1, SQLITE_TRANSIENT);
	if (result == SQLITE_OK && !clear)
		result = sqlite3_bind_text(stmt, 2, details.subtype.c_str(), -1, SQLITE_TRANSIENT);
	if (result == SQLITE_OK && !clear)
		result = sqlite3_bind_text(stmt, 3, hasBiasResistors ? details.r1.c_str() : "", -1, SQLITE_TRANSIENT);
	if (result == SQLITE_OK && !clear)
		result = sqlite3_bind_text(stmt, 4, hasBiasResistors ? details.r2.c_str() : "", -1, SQLITE_TRANSIENT);
	if (result == SQLITE_OK) result = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (result != SQLITE_DONE) return false;
	if (clear) transistorDetails.erase(original);
	else transistorDetails[original] = {details.subtype, hasBiasResistors ? details.r1 : "", hasBiasResistors ? details.r2 : ""};
	return true;
}

const std::string &BoardState::GetCapacitorDielectric(const std::string &original) const {
	static const std::string empty;
	auto it = capacitorDielectrics.find(original);
	return it == capacitorDielectrics.end() ? empty : it->second;
}

bool BoardState::SetCapacitorDielectric(const std::string &original, const std::string &dielectric) {
	if (original.empty()) return false;
	if (!sqldb && (!Open(true) || !Init())) return false;
	const size_t start = dielectric.find_first_not_of(" \t\r\n");
	const bool clear = start == std::string::npos;
	const std::string value = clear ? "" : dielectric.substr(start, dielectric.find_last_not_of(" \t\r\n") - start + 1);
	const char *sql = clear
	    ? "DELETE FROM capacitor_dielectrics WHERE component=?;"
	    : "INSERT OR REPLACE INTO capacitor_dielectrics(component, dielectric) VALUES(?, ?);";
	sqlite3_stmt *stmt;
	if (sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
	int result = sqlite3_bind_text(stmt, 1, original.c_str(), -1, SQLITE_TRANSIENT);
	if (result == SQLITE_OK && !clear)
		result = sqlite3_bind_text(stmt, 2, value.c_str(), -1, SQLITE_TRANSIENT);
	if (result == SQLITE_OK) result = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (result != SQLITE_DONE) return false;
	if (clear) capacitorDielectrics.erase(original);
	else capacitorDielectrics[original] = value;
	return true;
}

double BoardState::GetComponentMaxVoltage(const std::string &original) const {
	auto it = componentMaxVoltages.find(original);
	return it == componentMaxVoltages.end() ? 0.0 : it->second;
}

bool BoardState::SetComponentMaxVoltage(const std::string &original, double volts) {
	if (original.empty() || !std::isfinite(volts) || volts < 0.0) return false;
	if (!sqldb && (!Open(true) || !Init())) return false;
	const bool clear = volts == 0.0;
	const char *sql = clear
	    ? "DELETE FROM component_max_voltages WHERE component=?;"
	    : "INSERT OR REPLACE INTO component_max_voltages(component, volts) VALUES(?, ?);";
	sqlite3_stmt *stmt;
	if (sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
	int result = sqlite3_bind_text(stmt, 1, original.c_str(), -1, SQLITE_TRANSIENT);
	if (result == SQLITE_OK && !clear) result = sqlite3_bind_double(stmt, 2, volts);
	if (result == SQLITE_OK) result = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (result != SQLITE_DONE) return false;
	if (clear) componentMaxVoltages.erase(original);
	else componentMaxVoltages[original] = volts;
	return true;
}

const std::string &BoardState::GetComponentTolerance(const std::string &original) const {
	static const std::string empty;
	auto it = componentTolerances.find(original);
	return it == componentTolerances.end() ? empty : it->second;
}

bool BoardState::SetComponentTolerance(const std::string &original, const std::string &tolerance) {
	if (original.empty()) return false;
	if (!sqldb && (!Open(true) || !Init())) return false;
	const size_t start = tolerance.find_first_not_of(" \t\r\n");
	const bool clear = start == std::string::npos;
	const std::string value = clear ? "" : tolerance.substr(start, tolerance.find_last_not_of(" \t\r\n") - start + 1);
	const char *sql = clear
	    ? "DELETE FROM component_tolerances WHERE component=?;"
	    : "INSERT OR REPLACE INTO component_tolerances(component, tolerance) VALUES(?, ?);";
	sqlite3_stmt *stmt;
	if (sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
	int result = sqlite3_bind_text(stmt, 1, original.c_str(), -1, SQLITE_TRANSIENT);
	if (result == SQLITE_OK && !clear)
		result = sqlite3_bind_text(stmt, 2, value.c_str(), -1, SQLITE_TRANSIENT);
	if (result == SQLITE_OK) result = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (result != SQLITE_DONE) return false;
	if (clear) componentTolerances.erase(original);
	else componentTolerances[original] = value;
	return true;
}

double BoardState::GetPinMaxVoltage(const std::string &component, const std::string &number) const {
	auto it = pinMaxVoltages.find({component, number});
	return it == pinMaxVoltages.end() ? 0.0 : it->second;
}

bool BoardState::SetPinMaxVoltage(const std::string &component, const std::string &number, double volts) {
	if (number.empty() || !std::isfinite(volts) || volts < 0.0) return false;
	if (!sqldb && (!Open(true) || !Init())) return false;
	const bool clear = volts == 0.0;
	const char *sql = clear
	    ? "DELETE FROM pin_max_voltages WHERE component=? AND number=?;"
	    : "INSERT OR REPLACE INTO pin_max_voltages(component, number, volts) VALUES(?, ?, ?);";
	sqlite3_stmt *stmt;
	if (sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
	int result = sqlite3_bind_text(stmt, 1, component.c_str(), -1, SQLITE_TRANSIENT);
	if (result == SQLITE_OK) result = sqlite3_bind_text(stmt, 2, number.c_str(), -1, SQLITE_TRANSIENT);
	if (result == SQLITE_OK && !clear) result = sqlite3_bind_double(stmt, 3, volts);
	if (result == SQLITE_OK) result = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (result != SQLITE_DONE) return false;
	if (clear) pinMaxVoltages.erase({component, number});
	else pinMaxVoltages[{component, number}] = volts;
	return true;
}

bool BoardState::SetComponentIdentity(const std::string &original, const std::string &alias, bool rename,
                                      EComponentType type, bool reclassify, const std::string &revision,
                                      const std::string *value) {
	if (!EnsureDatabase(true)) return false;
	if (!BoardStateSQLite::BeginSavepoint(sqldb, "component_identity")) return false;

	const auto previousAlias = componentRenames.find(original);
	const std::string oldAlias = previousAlias == componentRenames.end() ? "" : previousAlias->second;
	const auto previousType = componentTypes.find(original);
	const auto oldType = previousType == componentTypes.end() ? kComponentTypeCount : previousType->second;
	const std::string oldValue = GetAssignedComponentMeasurement(original, revision);
	const bool hadRevisionMap = !revision.empty() && revisionComponentMeasurements.count(revision) != 0;
	const size_t priorVersion = measurementVersion;
	const bool saved = (!rename || (alias.empty() ? RemoveComponentRename(original) : SetComponentRename(original, alias))) &&
	                   (!reclassify || (type == kComponentTypeCount ? RemoveComponentType(original) : SetComponentType(original, type))) &&
	                   (!value || SetComponentMeasurement(original, *value, revision));
	if (BoardStateSQLite::FinishSavepoint(sqldb, "component_identity", saved)) return true;

	if (rename) {
		if (oldAlias.empty()) componentRenames.erase(original);
		else componentRenames[original] = oldAlias;
	}
	if (reclassify) {
		if (oldType == kComponentTypeCount) componentTypes.erase(original);
		else componentTypes[original] = oldType;
	}
	if (value) {
		if (revision.empty()) {
			if (oldValue.empty()) componentMeasurements.erase(original);
			else componentMeasurements[original] = oldValue;
		} else if (!hadRevisionMap) {
			revisionComponentMeasurements.erase(revision);
		} else {
			auto &measurements = revisionComponentMeasurements[revision];
			if (oldValue.empty()) measurements.erase(original);
			else measurements[original] = oldValue;
		}
		measurementVersion = priorVersion;
	}
	return false;
}

bool BoardState::SetComponentType(const std::string &original, EComponentType type) {
	if (!sqldb && !Open(true)) return false;
	if (!Init()) return false;

	static const char sql[] = "INSERT OR REPLACE INTO component_types(component, type) VALUES(?, ?);";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;

	sqlite3_bind_text(stmt, 1, original.c_str(), -1, SQLITE_TRANSIENT);
	sqlite3_bind_int(stmt, 2, (int)type);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);

	if (r == SQLITE_DONE) {
		componentTypes[original] = type;
		return true;
	}
	return false;
}

bool BoardState::RemoveComponentType(const std::string &original) {
	if (!sqldb) return false;
	static const char sql[] = "DELETE FROM component_types WHERE component=?;";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, original.c_str(), -1, SQLITE_TRANSIENT);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r == SQLITE_DONE) {
		componentTypes.erase(original);
		return true;
	}
	return false;
}

bool BoardState::SetComponentICDetails(const std::string &original, const std::string &name, const std::string &top_mark) {
	if (name.empty() && top_mark.empty()) return RemoveComponentICDetails(original);
	if (!sqldb && !Open(true)) return false;
	if (!Init()) return false;
	static const char sql[] = "INSERT OR REPLACE INTO component_ic_details(component, name, top_mark) VALUES(?, ?, ?);";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, original.c_str(), -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 2, name.c_str(), -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 3, top_mark.c_str(), -1, SQLITE_TRANSIENT);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r == SQLITE_DONE) {
		componentICDetails[original] = {name, top_mark};
		return true;
	}
	return false;
}

bool BoardState::RemoveComponentICDetails(const std::string &original) {
	if (!sqldb) return false;
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, "DELETE FROM component_ic_details WHERE component=?;", -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, original.c_str(), -1, SQLITE_TRANSIENT);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r == SQLITE_DONE) {
		componentICDetails.erase(original);
		return true;
	}
	return false;
}

bool BoardState::SetComponentSource(const std::string &original, const ComponentSource &source) {
	if (!sqldb && !Open(true)) return false;
	if (!Init()) return false;
	const bool empty = source.manufacturer.empty() && source.partNumber.empty();
	const char *sql = empty ? "DELETE FROM component_sources WHERE component=?;"
	                        : "INSERT OR REPLACE INTO component_sources(component, manufacturer, part_number) VALUES(?, ?, ?);";
	sqlite3_stmt *stmt;
	if (sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, original.c_str(), -1, SQLITE_TRANSIENT);
	if (!empty) {
		sqlite3_bind_text(stmt, 2, source.manufacturer.c_str(), -1, SQLITE_TRANSIENT);
		sqlite3_bind_text(stmt, 3, source.partNumber.c_str(), -1, SQLITE_TRANSIENT);
	}
	const int result = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (result != SQLITE_DONE) return false;
	if (empty) componentSources.erase(original);
	else componentSources[original] = source;
	return true;
}

bool BoardState::SetComponentMerge(const std::string &survivor, const std::string &absorbed, const ComponentOffset &offset) {
	if (survivor.empty() || absorbed.empty() || survivor == absorbed) return false;
	if (!sqldb && !Open(true)) return false;
	if (!Init()) return false;
	static const char sql[] = "INSERT OR REPLACE INTO component_merges(survivor, absorbed, dx, dy, angle, mirrored) VALUES(?, ?, ?, ?, ?, ?);";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, survivor.c_str(), -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 2, absorbed.c_str(), -1, SQLITE_TRANSIENT);
	sqlite3_bind_double(stmt, 3, offset.dx);
	sqlite3_bind_double(stmt, 4, offset.dy);
	sqlite3_bind_double(stmt, 5, offset.angle);
	sqlite3_bind_int(stmt, 6, offset.mirrored);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r != SQLITE_DONE) return false;
	componentMerges.erase(std::remove_if(componentMerges.begin(), componentMerges.end(),
	    [&](const std::pair<std::string, std::string> &merge) { return merge.second == absorbed; }), componentMerges.end());
	componentMerges.emplace_back(survivor, absorbed);
	mergedComponentOffsets[survivor] = offset;
	return true;
}

bool BoardState::RemoveComponentMerge(const std::string &survivor, const std::string &absorbed) {
	if (!sqldb) return false;
	static const char sql[] = "DELETE FROM component_merges WHERE survivor=? AND absorbed=?;";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, survivor.c_str(), -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 2, absorbed.c_str(), -1, SQLITE_TRANSIENT);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r != SQLITE_DONE) return false;
	componentMerges.erase(std::remove_if(componentMerges.begin(), componentMerges.end(),
	    [&](const std::pair<std::string, std::string> &merge) { return merge.first == survivor && merge.second == absorbed; }), componentMerges.end());
	mergedComponentOffsets.erase(survivor);
	return true;
}

bool BoardState::SetTestPadSplit(const TestPadSplit &split, bool enabled) {
	if ((!sqldb && !Open(true)) || !Init()) return false;
	const char *sql = enabled
	    ? "INSERT INTO test_pad_splits(source, detached, pin, x, y, radius, retained_x, retained_y) VALUES(?, ?, ?, ?, ?, ?, ?, ?);"
	    : "DELETE FROM test_pad_splits WHERE source=? AND detached=?;";
	sqlite3_stmt *stmt;
	if (sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, split.source.c_str(), -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 2, split.detached.c_str(), -1, SQLITE_TRANSIENT);
	if (enabled) {
		sqlite3_bind_text(stmt, 3, split.pin.c_str(), -1, SQLITE_TRANSIENT);
		sqlite3_bind_double(stmt, 4, split.x);
		sqlite3_bind_double(stmt, 5, split.y);
		sqlite3_bind_double(stmt, 6, split.radius);
		sqlite3_bind_double(stmt, 7, split.retainedX);
		sqlite3_bind_double(stmt, 8, split.retainedY);
	}
	const bool saved = sqlite3_step(stmt) == SQLITE_DONE && sqlite3_changes(sqldb) == 1;
	sqlite3_finalize(stmt);
	if (saved) {
		if (enabled) testPadSplits.emplace(split.source, split);
		else testPadSplits.erase(split.source);
	}
	return saved;
}

bool BoardState::SetNetVoltage(const std::string &original, bool set_expected, float expected, bool set_actual, float actual) {
	if (original.empty()) return false;
	if (!set_expected && !set_actual) {
		if (!sqldb) return true;
		return RemoveNetVoltage(original);
	}
	if ((set_expected && !std::isfinite(expected)) || (set_actual && !std::isfinite(actual))) return false;
	if (!EnsureDatabase(true)) return false;

	NetVoltageEntry ve;
	ve.has_expected = set_expected;
	ve.expected     = set_expected ? expected : 0.0f;
	ve.has_actual   = set_actual;
	ve.actual       = set_actual ? actual : 0.0f;

	auto stmt = Prepare(sqldb, "INSERT OR REPLACE INTO net_voltages(net, expected, actual) VALUES(?, ?, ?);");
	if (!stmt) return false;

	const bool ok =
	    BindText(stmt.get(), 1, original) &&
	    (ve.has_expected ? sqlite3_bind_double(stmt.get(), 2, ve.expected) : sqlite3_bind_null(stmt.get(), 2)) == SQLITE_OK &&
	    (ve.has_actual ? sqlite3_bind_double(stmt.get(), 3, ve.actual) : sqlite3_bind_null(stmt.get(), 3)) == SQLITE_OK &&
	    sqlite3_step(stmt.get()) == SQLITE_DONE;
	if (!ok) {
		SDL_LogError(SDL_LOG_CATEGORY_ERROR, "SetNetVoltage failed: %s", sqlite3_errmsg(sqldb));
		return false;
	}
	netVoltages[original] = ve;
	return true;
}

bool BoardState::RemoveNetVoltage(const std::string &original) {
	if (!sqldb) return false;
	const char *sql = "DELETE FROM net_voltages WHERE net=?;";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, original.c_str(), -1, SQLITE_TRANSIENT);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r == SQLITE_DONE) {
		netVoltages.erase(original);
		return true;
	}
	return false;
}

int BoardState::GetComponentState(const std::string &original, const std::string &revision) const {
	if (!revision.empty()) {
		const int state = GetRevisionComponentState(revision, original);
		if (state != kRevisionDefault) return state;
	}
	const auto it = boardComponentStates.find(original);
	return it == boardComponentStates.end() ? kRevisionPopulated : it->second;
}

bool BoardState::SetBoardComponentState(const std::string &original, int state) {
	if (original.empty() || (state != kRevisionPopulated && state != kRevisionEmpty && state != COPPER_BYPASSED))
		return false;
	if (!sqldb && (!Open(true) || !Init())) return false;
	const bool populated = state == kRevisionPopulated;
	const char *sql = populated ? "DELETE FROM component_empty WHERE component=?;"
	                            : "INSERT OR REPLACE INTO component_empty(component, state) VALUES(?, ?);";
	sqlite3_stmt *stmt;
	if (sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
	int result = sqlite3_bind_text(stmt, 1, original.c_str(), -1, SQLITE_TRANSIENT);
	if (result == SQLITE_OK && !populated) result = sqlite3_bind_int(stmt, 2, state);
	if (result == SQLITE_OK) result = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (result != SQLITE_DONE) return false;
	if (populated) boardComponentStates.erase(original);
	else boardComponentStates[original] = state;
	return true;
}

bool BoardState::SetPinEmpty(const std::string &comp_original, const std::string &pin_number) {
	if (!sqldb && !Open(true)) return false;
	if (!Init()) return false;
	std::string key = comp_original + ":" + pin_number;
	static const char sql[] = "INSERT OR IGNORE INTO pin_empty(pin) VALUES(?);";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, key.c_str(), -1, SQLITE_TRANSIENT);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r == SQLITE_DONE) {
		pinEmpty.insert(key);
		return true;
	}
	return false;
}

bool BoardState::RemovePinEmpty(const std::string &comp_original, const std::string &pin_number) {
	if (!sqldb) return false;
	std::string key = comp_original + ":" + pin_number;
	static const char sql[] = "DELETE FROM pin_empty WHERE pin=?;";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, key.c_str(), -1, SQLITE_TRANSIENT);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r == SQLITE_DONE) {
		pinEmpty.erase(key);
		return true;
	}
	return false;
}

bool BoardState::SetTestPadOutline(const std::string &original, TestPadOutline shape) {
	if (original.empty() || (shape != kDefaultTestPadOutline && shape != kTestPadOutlineCircle &&
	                         shape != kTestPadOutlineSquare)) return false;
	if (!sqldb && (!Open(true) || !Init())) return false;
	bool clear = shape == kDefaultTestPadOutline;
	const char *sql = clear ? "DELETE FROM test_pad_outlines WHERE component=?;"
	                        : "INSERT OR REPLACE INTO test_pad_outlines(component, shape) VALUES(?, ?);";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;
	r = sqlite3_bind_text(stmt, 1, original.c_str(), -1, SQLITE_TRANSIENT);
	if (r == SQLITE_OK && !clear) r = sqlite3_bind_int(stmt, 2, shape);
	if (r == SQLITE_OK) r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r != SQLITE_DONE) return false;
	if (clear) testPadOutlines.erase(original);
	else testPadOutlines[original] = shape;
	return true;
}

bool BoardState::SetPinDeleted(const std::string &comp_original, const std::string &pin_number) {
	if (!sqldb && !Open(true)) return false;
	if (!Init()) return false;
	std::string key = comp_original + ":" + pin_number;
	static const char sql[] = "INSERT OR IGNORE INTO pin_deleted(pin) VALUES(?);";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, key.c_str(), -1, SQLITE_TRANSIENT);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r == SQLITE_DONE) {
		pinDeleted.insert(key);
		return true;
	}
	return false;
}

bool BoardState::RemovePinDeleted(const std::string &comp_original, const std::string &pin_number) {
	if (!sqldb) return false;
	std::string key = comp_original + ":" + pin_number;
	static const char sql[] = "DELETE FROM pin_deleted WHERE pin=?;";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, key.c_str(), -1, SQLITE_TRANSIENT);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r == SQLITE_DONE) {
		pinDeleted.erase(key);
		return true;
	}
	return false;
}

bool BoardState::SetPinRename(const std::string &comp_original, const std::string &pin_original, const std::string &alias) {
	if (!sqldb && !Open(true)) return false;
	if (!Init()) return false;
	std::string key = comp_original + ":" + pin_original;
	static const char sql[] = "INSERT OR REPLACE INTO renames(type, original, alias) VALUES('pin', ?, ?);";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, key.c_str(), -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 2, alias.c_str(), -1, SQLITE_TRANSIENT);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r == SQLITE_DONE) {
		pinRenames[key] = alias;
		return true;
	}
	return false;
}

bool BoardState::RemovePinRename(const std::string &comp_original, const std::string &pin_original) {
	if (!sqldb) return false;
	std::string key = comp_original + ":" + pin_original;
	static const char sql[] = "DELETE FROM renames WHERE type='pin' AND original=?;";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, key.c_str(), -1, SQLITE_TRANSIENT);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r == SQLITE_DONE) {
		pinRenames.erase(key);
		return true;
	}
	return false;
}

bool BoardState::SetPinFunction(const std::string &comp_original, const std::string &pin_original, const std::string &function) {
	if (!sqldb && !Open(true)) return false;
	if (!Init()) return false;
	std::string key = comp_original + ":" + pin_original;
	static const char sql[] = "INSERT OR REPLACE INTO pin_functions(pin, function) VALUES(?, ?);";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, key.c_str(), -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 2, function.c_str(), -1, SQLITE_TRANSIENT);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r == SQLITE_DONE) {
		pinFunctions[key] = function;
		return true;
	}
	return false;
}

bool BoardState::RemovePinFunction(const std::string &comp_original, const std::string &pin_original) {
	if (!sqldb) return false;
	std::string key = comp_original + ":" + pin_original;
	static const char sql[] = "DELETE FROM pin_functions WHERE pin=?;";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, key.c_str(), -1, SQLITE_TRANSIENT);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r == SQLITE_DONE) {
		pinFunctions.erase(key);
		return true;
	}
	return false;
}

bool BoardState::SetComponentDatasheet(const std::string &comp_original, const std::string &path) {
	if (comp_original.empty()) return false;
	if (!sqldb && !Open(true)) return false;
	if (!Init()) return false;
	const char *sql = path.empty() ? "DELETE FROM component_datasheets WHERE component=?;"
	                              : "INSERT OR REPLACE INTO component_datasheets(component, path) VALUES(?, ?);";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, comp_original.c_str(), -1, SQLITE_TRANSIENT);
	if (!path.empty()) sqlite3_bind_text(stmt, 2, path.c_str(), -1, SQLITE_TRANSIENT);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r != SQLITE_DONE) return false;
	if (path.empty()) componentDatasheets.erase(comp_original);
	else componentDatasheets[comp_original] = path;
	return true;
}

bool BoardState::SetDatasheetPinDescription(const std::string &comp_original, const std::string &pin_original,
                                            const std::string &description) {
	if (comp_original.empty() || pin_original.empty()) return false;
	if (!sqldb && !Open(true)) return false;
	if (!Init()) return false;
	const std::string key = comp_original + ":" + pin_original;
	const char *sql = description.empty() ? "DELETE FROM datasheet_pin_descriptions WHERE pin=?;"
	    : "INSERT OR REPLACE INTO datasheet_pin_descriptions(pin, description) VALUES(?, ?);";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, key.c_str(), -1, SQLITE_TRANSIENT);
	if (!description.empty()) sqlite3_bind_text(stmt, 2, description.c_str(), -1, SQLITE_TRANSIENT);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r != SQLITE_DONE) return false;
	if (description.empty()) datasheetPinDescriptions.erase(key);
	else datasheetPinDescriptions[key] = description;
	return true;
}

BoardState::ComponentOffset BoardState::GetFootprintOffset(const std::string &original) const {
	auto merged = mergedComponentOffsets.find(original);
	if (merged != mergedComponentOffsets.end()) return merged->second;
	auto native = componentOffsets.find(original);
	return native != componentOffsets.end() ? native->second : ComponentOffset{};
}

bool BoardState::SetComponentOffset(const std::string &comp_original, const ComponentOffset &offset, float pivotX, float pivotY) {
	if (!EnsureDatabase(true)) return false;

	// Explicit user pads are stored in absolute board coordinates. Advance them
	// with the offset so they still match the footprint when it is reconstructed.
	const bool merged = mergedComponentOffsets.count(comp_original) != 0;
	const auto old = GetFootprintOffset(comp_original);
	const float dx = offset.dx - old.dx, dy = offset.dy - old.dy;
	// A reflection reverses the old rotation when composing the change of orientation.
	const bool reflect = offset.mirrored != old.mirrored;
	const float radians = (offset.angle - (reflect ? -old.angle : old.angle)) * std::acos(-1.f) / 180.f;
	const float cosine = std::cos(radians), sine = std::sin(radians);
	const bool hasPads = std::any_of(userComponentPins.begin(), userComponentPins.end(),
	    [&](const UserComponentPin &pad) { return pad.comp_name == comp_original; });

	if (!BoardStateSQLite::BeginSavepoint(sqldb, "component_transform")) return false;
	const char *sql = merged ? "UPDATE component_merges SET dx=?2, dy=?3, angle=?4, mirrored=?5 WHERE survivor=?1;"
	                         : "INSERT OR REPLACE INTO component_offsets(component, dx, dy, angle, mirrored) VALUES(?, ?, ?, ?, ?);";
	auto stmt = Prepare(sqldb, sql);
	bool saved = stmt &&
	    BindText(stmt.get(), 1, comp_original) &&
	    sqlite3_bind_double(stmt.get(), 2, offset.dx) == SQLITE_OK &&
	    sqlite3_bind_double(stmt.get(), 3, offset.dy) == SQLITE_OK &&
	    sqlite3_bind_double(stmt.get(), 4, offset.angle) == SQLITE_OK &&
	    sqlite3_bind_int(stmt.get(), 5, offset.mirrored ? 1 : 0) == SQLITE_OK &&
	    sqlite3_step(stmt.get()) == SQLITE_DONE && (!merged || sqlite3_changes(sqldb) >= 1);
	stmt.reset();

	std::vector<std::pair<UserComponentPin *, UserComponentPin>> updates;
	if (saved && hasPads) {
		stmt = Prepare(sqldb, "UPDATE user_component_pins SET x=?, y=? WHERE comp=? AND number=?;");
		saved = static_cast<bool>(stmt);
		for (auto &pad : userComponentPins) {
			if (!saved) break;
			if (pad.comp_name != comp_original) continue;
			const float x = reflect ? pivotX - pad.x : pad.x - pivotX, y = pad.y - pivotY;
			auto updated = pad;
			updated.x = pivotX + x * cosine - y * sine + dx;
			updated.y = pivotY + x * sine + y * cosine + dy;
			sqlite3_reset(stmt.get());
			saved = sqlite3_bind_double(stmt.get(), 1, updated.x) == SQLITE_OK &&
			        sqlite3_bind_double(stmt.get(), 2, updated.y) == SQLITE_OK &&
			        BindText(stmt.get(), 3, pad.comp_name) &&
			        BindText(stmt.get(), 4, pad.number) &&
			        sqlite3_step(stmt.get()) == SQLITE_DONE && sqlite3_changes(sqldb) == 1;
			updates.emplace_back(&pad, std::move(updated));
		}
		stmt.reset();
	}
	if (!BoardStateSQLite::FinishSavepoint(sqldb, "component_transform", saved)) return false;
	for (auto &update : updates) *update.first = std::move(update.second);
	(merged ? mergedComponentOffsets : componentOffsets)[comp_original] = offset;
	return true;
}

bool BoardState::SetComponentSize(const std::string &comp_original, const ComponentSize &size) {
	if (!sqldb && !Open(true)) return false;
	if (!Init()) return false;
	static const char sql[] = "INSERT OR REPLACE INTO component_sizes("
	                          "component, w, h, outline_only, pin_scale, fixed_pins, pin_layout_w, pin_layout_h) VALUES(?, ?, ?, ?, ?, ?, ?, ?);";
	sqlite3_stmt *stmt;
	if (sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, comp_original.c_str(), -1, SQLITE_TRANSIENT);
	sqlite3_bind_double(stmt, 2, size.w);
	sqlite3_bind_double(stmt, 3, size.h);
	sqlite3_bind_int(stmt, 4, size.outlineOnly);
	sqlite3_bind_double(stmt, 5, size.pinScale);
	sqlite3_bind_int(stmt, 6, size.fixedPins);
	sqlite3_bind_double(stmt, 7, size.pinLayoutW);
	sqlite3_bind_double(stmt, 8, size.pinLayoutH);
	int r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r != SQLITE_DONE) return false;
	componentSizes[comp_original] = size;
	return true;
}

bool BoardState::RemoveComponentSize(const std::string &comp_original) {
	if (!sqldb) return false;
	static const char sql[] = "DELETE FROM component_sizes WHERE component=?;";
	sqlite3_stmt *stmt;
	if (sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, comp_original.c_str(), -1, SQLITE_TRANSIENT);
	int r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r != SQLITE_DONE) return false;
	componentSizes.erase(comp_original);
	return true;
}

namespace {
using PinAliases = std::unordered_map<std::string, std::string>;

bool WritePinAliases(sqlite3 *sqldb, const PinAliases &aliases) {
	bool ok = true;
	for (const auto &alias : aliases) {
		if (!ok) break;
		const bool remove = alias.second.empty();
		const char *query = remove ? "DELETE FROM renames WHERE type='pin' AND original=?;" :
		    "INSERT OR REPLACE INTO renames(type, original, alias) VALUES('pin', ?, ?);";
		sqlite3_stmt *stmt = nullptr;
		ok = sqlite3_prepare_v2(sqldb, query, -1, &stmt, nullptr) == SQLITE_OK &&
		     sqlite3_bind_text(stmt, 1, alias.first.c_str(), -1, SQLITE_TRANSIENT) == SQLITE_OK &&
		     (remove || sqlite3_bind_text(stmt, 2, alias.second.c_str(), -1, SQLITE_TRANSIENT) == SQLITE_OK) &&
		     sqlite3_step(stmt) == SQLITE_DONE;
		sqlite3_finalize(stmt);
	}
	return ok;
}

void ApplyPinAliases(PinAliases &pinRenames, const PinAliases &aliases) {
	for (const auto &alias : aliases) {
		if (alias.second.empty()) pinRenames.erase(alias.first);
		else pinRenames[alias.first] = alias.second;
	}
}
} // namespace

bool BoardState::SetPinRenames(const std::unordered_map<std::string, std::string> &aliases) {
	if (aliases.empty()) return true;
	if ((!sqldb && !Open(true)) || !Init()) return false;
	if (sqlite3_exec(sqldb, "SAVEPOINT rename_pins;", nullptr, nullptr, nullptr) != SQLITE_OK) return false;
	if (!WritePinAliases(sqldb, aliases) || sqlite3_exec(sqldb, "RELEASE rename_pins;", nullptr, nullptr, nullptr) != SQLITE_OK) {
		sqlite3_exec(sqldb, "ROLLBACK TO rename_pins; RELEASE rename_pins;", nullptr, nullptr, nullptr);
		return false;
	}
	ApplyPinAliases(pinRenames, aliases);
	return true;
}

bool BoardState::SetPinAlignments(const std::string &component, const PinAlignments &alignments,
                                  const std::unordered_map<std::string, std::string> &pinAliases) {
	if ((!sqldb && !Open(true)) || !Init()) return false;
	if (sqlite3_exec(sqldb, "SAVEPOINT fit_pads;", nullptr, nullptr, nullptr) != SQLITE_OK) return false;
	sqlite3_stmt *stmt = nullptr;
	bool ok = sqlite3_prepare_v2(sqldb, "DELETE FROM aligned_pin_edges WHERE component=?;", -1, &stmt, nullptr) == SQLITE_OK &&
	          sqlite3_bind_text(stmt, 1, component.c_str(), -1, SQLITE_TRANSIENT) == SQLITE_OK &&
	          sqlite3_step(stmt) == SQLITE_DONE;
	sqlite3_finalize(stmt);
	stmt = nullptr;
	const char *sql = "INSERT INTO aligned_pin_edges(component,pin,edge,u,v,radius) VALUES(?,?,?,?,?,?);";
	ok = ok && sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr) == SQLITE_OK &&
	     sqlite3_bind_text(stmt, 1, component.c_str(), -1, SQLITE_TRANSIENT) == SQLITE_OK;
	for (const auto &entry : alignments) {
		if (!ok) break;
		const auto &pad = entry.second;
		ok = sqlite3_reset(stmt) == SQLITE_OK &&
		     sqlite3_bind_text(stmt, 2, entry.first.c_str(), -1, SQLITE_TRANSIENT) == SQLITE_OK &&
		     sqlite3_bind_int(stmt, 3, pad.edge) == SQLITE_OK &&
		     sqlite3_bind_double(stmt, 4, pad.u) == SQLITE_OK && sqlite3_bind_double(stmt, 5, pad.v) == SQLITE_OK &&
		     sqlite3_bind_double(stmt, 6, pad.radius) == SQLITE_OK && sqlite3_step(stmt) == SQLITE_DONE;
	}
	sqlite3_finalize(stmt);
	ok = ok && WritePinAliases(sqldb, pinAliases);
	if (!ok || sqlite3_exec(sqldb, "RELEASE fit_pads;", nullptr, nullptr, nullptr) != SQLITE_OK) {
		sqlite3_exec(sqldb, "ROLLBACK TO fit_pads; RELEASE fit_pads;", nullptr, nullptr, nullptr);
		return false;
	}
	ApplyPinAliases(pinRenames, pinAliases);
	if (alignments.empty()) pinAlignments.erase(component);
	else pinAlignments[component] = alignments;
	return true;
}

bool BoardState::SetComponentPackage(const std::string &comp_original, const std::string &package) {
	if (!sqldb && !Open(true)) return false;
	if (!Init()) return false;
	sqlite3_stmt *stmt;
	const char *sql = package.empty()
	                       ? "DELETE FROM component_packages WHERE component=?;"
	                       : "INSERT OR REPLACE INTO component_packages(component, package) VALUES(?, ?);";
	if (sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, comp_original.c_str(), -1, SQLITE_TRANSIENT);
	if (!package.empty()) sqlite3_bind_text(stmt, 2, package.c_str(), -1, SQLITE_TRANSIENT);
	int r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r != SQLITE_DONE) return false;
	if (package.empty()) componentPackages.erase(comp_original);
	else componentPackages[comp_original] = package;
	return true;
}

std::string BoardState::GetRevisionPinNet(const std::string &revision, const std::string &pinKey) const {
	const auto scope = revisionPinNets.find(revision);
	if (scope == revisionPinNets.end()) return {};
	const auto it = scope->second.find(pinKey);
	return it == scope->second.end() ? std::string{} : it->second;
}

bool BoardState::SetRevisionPinNet(const std::string &revision, const std::string &pinKey, const std::string &net) {
	if (revision.empty() || std::find(revisions.begin(), revisions.end(), revision) == revisions.end()) return false;
	if (!sqldb && !Open(true)) return false;
	if (!Init()) return false;
	const char *sql = net.empty()
	    ? "DELETE FROM revision_pin_nets WHERE revision=?1 AND pin=?2;"
	    : "INSERT OR REPLACE INTO revision_pin_nets(revision, pin, net) VALUES(?1, ?2, ?3);";
	sqlite3_stmt *stmt;
	if (sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, revision.c_str(), -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 2, pinKey.c_str(), -1, SQLITE_TRANSIENT);
	if (!net.empty()) sqlite3_bind_text(stmt, 3, net.c_str(), -1, SQLITE_TRANSIENT);
	const int result = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (result != SQLITE_DONE) return false;
	if (net.empty()) {
		auto scope = revisionPinNets.find(revision);
		if (scope != revisionPinNets.end()) {
			scope->second.erase(pinKey);
			if (scope->second.empty()) revisionPinNets.erase(scope);
		}
	} else {
		revisionPinNets[revision][pinKey] = net;
	}
	return true;
}

namespace {
bool WritePadConnection(sqlite3 *db, const BoardState::PadConnection &connection, bool enabled, const std::string &net) {
	const auto &first = connection.first;
	const auto &second = connection.second;
	const char *sql = enabled
	    ? "INSERT INTO pad_connections(owner_a, pin_a, owner_b, pin_b, resolved_net) VALUES(?1, ?2, ?3, ?4, ?5) "
	      "ON CONFLICT(owner_a, pin_a, owner_b, pin_b) DO UPDATE SET resolved_net=excluded.resolved_net;"
	    : "DELETE FROM pad_connections WHERE owner_a=?1 AND pin_a=?2 AND owner_b=?3 AND pin_b=?4;";
	sqlite3_stmt *stmt;
	if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
	const bool saved = sqlite3_bind_text(stmt, 1, first.first.c_str(), -1, SQLITE_TRANSIENT) == SQLITE_OK &&
	    sqlite3_bind_text(stmt, 2, first.second.c_str(), -1, SQLITE_TRANSIENT) == SQLITE_OK &&
	    sqlite3_bind_text(stmt, 3, second.first.c_str(), -1, SQLITE_TRANSIENT) == SQLITE_OK &&
	    sqlite3_bind_text(stmt, 4, second.second.c_str(), -1, SQLITE_TRANSIENT) == SQLITE_OK &&
	    (!enabled || sqlite3_bind_text(stmt, 5, net.c_str(), -1, SQLITE_TRANSIENT) == SQLITE_OK) &&
	    sqlite3_step(stmt) == SQLITE_DONE;
	sqlite3_finalize(stmt);
	return saved;
}

bool WritePinNet(sqlite3 *db, const std::string &key, const std::string &net) {
	const char *sql = net.empty() ? "DELETE FROM pin_nets WHERE pin=?;"
	                              : "INSERT OR REPLACE INTO pin_nets(pin, net) VALUES(?, ?);";
	sqlite3_stmt *stmt;
	if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
	const bool saved = sqlite3_bind_text(stmt, 1, key.c_str(), -1, SQLITE_TRANSIENT) == SQLITE_OK &&
	    (net.empty() || sqlite3_bind_text(stmt, 2, net.c_str(), -1, SQLITE_TRANSIENT) == SQLITE_OK) &&
	    sqlite3_step(stmt) == SQLITE_DONE;
	sqlite3_finalize(stmt);
	return saved;
}
}

bool BoardState::SetPadConnection(PadConnection connection, bool enabled, const std::string &resolvedNet) {
	auto &first = connection.first;
	auto &second = connection.second;
	if (first.first.empty() || first.second.empty() || second.first.empty() || second.second.empty() || first == second)
		return false;
	if (second < first) std::swap(first, second);
	if ((!sqldb && !Open(true)) || !Init() || !WritePadConnection(sqldb, connection, enabled, resolvedNet)) return false;
	if (enabled && resolvedNet.empty()) padConnections.insert(connection);
	else padConnections.erase(connection);
	if (enabled && !resolvedNet.empty()) resolvedPadConnections[connection] = resolvedNet;
	else resolvedPadConnections.erase(connection);
	return true;
}

bool BoardState::SetPadResolution(const PadConnection &connection, const std::string &net,
                                  const std::array<std::string, 2> &previousOverrides) {
	// An empty net undoes resolution. Restore missing overrides as missing so file nets still follow the board.
	if (net.empty() ? !resolvedPadConnections.count(connection) : !padConnections.count(connection)) return false;
	if ((!sqldb && !Open(true)) || !Init()) return false;
	const std::array<std::string, 2> keys{{connection.first.first + ":" + connection.first.second,
	                                      connection.second.first + ":" + connection.second.second}};
	const auto values = net.empty() ? previousOverrides : std::array<std::string, 2>{{net, net}};
	if (sqlite3_exec(sqldb, "SAVEPOINT pad_resolution;", nullptr, nullptr, nullptr) != SQLITE_OK) return false;
	if (!WritePinNet(sqldb, keys[0], values[0]) || !WritePinNet(sqldb, keys[1], values[1]) ||
	    !WritePadConnection(sqldb, connection, true, net) ||
	    sqlite3_exec(sqldb, "RELEASE pad_resolution;", nullptr, nullptr, nullptr) != SQLITE_OK) {
		sqlite3_exec(sqldb, "ROLLBACK TO pad_resolution; RELEASE pad_resolution;", nullptr, nullptr, nullptr);
		return false;
	}
	for (size_t i = 0; i < keys.size(); ++i) {
		if (values[i].empty()) pinNets.erase(keys[i]);
		else pinNets[keys[i]] = values[i];
	}
	if (net.empty()) {
		resolvedPadConnections.erase(connection);
		padConnections.insert(connection);
	} else {
		padConnections.erase(connection);
		resolvedPadConnections[connection] = net;
	}
	return true;
}

bool BoardState::SetPinNet(const std::string &comp_original, const std::string &pin_original, const std::string &net_name) {
	if ((!sqldb && !Open(true)) || !Init()) return false;
	const std::string key = comp_original + ":" + pin_original;
	if (!WritePinNet(sqldb, key, net_name)) return false;
	if (net_name.empty()) pinNets.erase(key);
	else pinNets[key] = net_name;
	return true;
}

bool BoardState::RemovePinNet(const std::string &comp_original, const std::string &pin_original) {
	return sqldb && SetPinNet(comp_original, pin_original, "");
}

bool BoardState::SetViewState(float scale, float dx, float dy, int rotation, int side) {
	if (!sqldb && !Open(true)) return false;
	if (!Init()) return false;
	static const char sql[] = "INSERT OR REPLACE INTO view_state(id, scale, dx, dy, rotation, side) VALUES(1, ?, ?, ?, ?, ?);";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;
	sqlite3_bind_double(stmt, 1, scale);
	sqlite3_bind_double(stmt, 2, dx);
	sqlite3_bind_double(stmt, 3, dy);
	sqlite3_bind_int(stmt, 4, rotation);
	sqlite3_bind_int(stmt, 5, side);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r == SQLITE_DONE) {
		viewState = {true, scale, dx, dy, rotation, side};
		return true;
	}
	return false;
}

bool BoardState::SetSelection(const std::unordered_set<std::string> &components, const std::string &pin) {
	if (!EnsureDatabase(true)) return false;
	if (!BoardStateSQLite::BeginSavepoint(sqldb, "selection_write")) return false;

	bool ok = BoardStateSQLite::Exec(sqldb, "DELETE FROM selected_components;");
	if (ok && !components.empty()) {
		auto stmt = Prepare(sqldb, "INSERT OR REPLACE INTO selected_components(component) VALUES(?);");
		ok = static_cast<bool>(stmt);
		for (const auto &comp : components) {
			if (!ok) break;
			sqlite3_reset(stmt.get());
			ok = BindText(stmt.get(), 1, comp) && sqlite3_step(stmt.get()) == SQLITE_DONE;
		}
	}

	if (ok) {
		if (pin.empty()) {
			ok = BoardStateSQLite::Exec(sqldb, "DELETE FROM selected_pin;");
		} else {
			auto stmt = Prepare(sqldb, "INSERT OR REPLACE INTO selected_pin(id, pin) VALUES(1, ?);");
			ok = stmt && BindText(stmt.get(), 1, pin) && sqlite3_step(stmt.get()) == SQLITE_DONE;
		}
	}

	if (!BoardStateSQLite::FinishSavepoint(sqldb, "selection_write", ok)) return false;
	selectedComponents = components;
	selectedPin        = pin;
	return true;
}

bool BoardState::RemoveComponentOffset(const std::string &comp_original) {
	if (!sqldb) return false;
	static const char sql[] = "DELETE FROM component_offsets WHERE component=?;";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, comp_original.c_str(), -1, SQLITE_TRANSIENT);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r == SQLITE_DONE) {
		componentOffsets.erase(comp_original);
		return true;
	}
	return false;
}

static bool WriteUserComponent(sqlite3 *sqldb, const BoardState::UserComponent &uc, bool replace) {
	const char *sql = replace ?
	    "INSERT OR REPLACE INTO user_components(name, x, y, w, h, side, revision) VALUES(?, ?, ?, ?, ?, ?, ?);" :
	    "INSERT INTO user_components(name, x, y, w, h, side, revision) SELECT ?, ?, ?, ?, ?, ?, ? "
	    "WHERE NOT EXISTS (SELECT 1 FROM user_bga WHERE name=?1 COLLATE NOCASE) "
	    "AND NOT EXISTS (SELECT 1 FROM user_components WHERE name=?1 COLLATE NOCASE) "
	    "AND NOT EXISTS (SELECT 1 FROM user_component_pins WHERE comp=?1 COLLATE NOCASE);";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, uc.name.c_str(), -1, SQLITE_TRANSIENT);
	sqlite3_bind_double(stmt, 2, uc.x);
	sqlite3_bind_double(stmt, 3, uc.y);
	sqlite3_bind_double(stmt, 4, uc.w);
	sqlite3_bind_double(stmt, 5, uc.h);
	sqlite3_bind_int(stmt, 6, uc.side);
	sqlite3_bind_text(stmt, 7, uc.revision.c_str(), -1, SQLITE_TRANSIENT);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	return r == SQLITE_DONE && sqlite3_changes(sqldb) == 1;
}

bool BoardState::AddUserComponent(const UserComponent &uc) {
	if ((!sqldb && !Open(true)) || !Init() || !WriteUserComponent(sqldb, uc, true)) return false;
	auto it = std::find_if(userComponents.begin(), userComponents.end(),
	                       [&](const UserComponent &u) { return u.name == uc.name; });
	if (it != userComponents.end()) *it = uc;
	else userComponents.push_back(uc);
	return true;
}

static bool ExecuteNamedStatement(sqlite3 *sqldb, const char *sql, const std::string &name) {
	if (!sqldb) return false;
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;
	r = sqlite3_bind_text(stmt, 1, name.c_str(), -1, SQLITE_TRANSIENT);
	if (r == SQLITE_OK) r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	return r == SQLITE_DONE;
}

bool BoardState::SetComponentDeleted(const std::string &original, bool deleted) {
	if ((!sqldb && !Open(true)) || !Init()) return false;
	const char *sql = deleted ? "INSERT OR IGNORE INTO deleted_components(component) VALUES(?);"
	                          : "DELETE FROM deleted_components WHERE component=?;";
	if (!ExecuteNamedStatement(sqldb, sql, original)) return false;
	if (deleted) deletedComponents.insert(original);
	else deletedComponents.erase(original);
	return true;
}

static void EraseUserComponent(std::vector<BoardState::UserComponent> &components, const std::string &name) {
	components.erase(std::remove_if(components.begin(), components.end(),
	    [&](const BoardState::UserComponent &uc) { return uc.name == name; }), components.end());
}

static const char kDeleteUserComponent[] = "DELETE FROM user_components WHERE name=?;";
static const char kDeleteUserPads[] = "DELETE FROM user_component_pins WHERE comp=?;";

static bool WriteUserPad(sqlite3_stmt *stmt, const BoardState::UserComponentPin &p) {
	sqlite3_reset(stmt);
	return BindText(stmt, 1, p.comp_name) &&
	       BindText(stmt, 2, p.number) &&
	       sqlite3_bind_double(stmt, 3, p.x) == SQLITE_OK &&
	       sqlite3_bind_double(stmt, 4, p.y) == SQLITE_OK &&
	       sqlite3_bind_double(stmt, 5, p.diameter) == SQLITE_OK &&
	       sqlite3_step(stmt) == SQLITE_DONE;
}

static bool InsertUserPads(sqlite3 *db, const std::string &name, const std::vector<BoardState::UserComponentPin> &pads) {
	if (pads.empty()) return true;
	auto stmt = Prepare(db, "INSERT INTO user_component_pins(comp, number, x, y, diameter) VALUES(?, ?, ?, ?, ?);");
	bool saved = static_cast<bool>(stmt);
	for (const auto &pad : pads) {
		if (!saved) break;
		saved = pad.comp_name == name && WriteUserPad(stmt.get(), pad);
	}
	return saved;
}

static bool PurgeComponentMetadataSQL(sqlite3 *db, const std::string &original) {
	static const char *const kComponentTables[] = {
	    "DELETE FROM renames WHERE type='component' AND original=?1;",
	    "DELETE FROM measurements WHERE component=?1;",
	    "DELETE FROM revision_component_measurements WHERE component=?1;",
	    "DELETE FROM transistor_subtypes WHERE component=?1;",
	    "DELETE FROM capacitor_dielectrics WHERE component=?1;",
	    "DELETE FROM component_max_voltages WHERE component=?1;",
	    "DELETE FROM component_tolerances WHERE component=?1;",
	    "DELETE FROM pin_max_voltages WHERE component=?1;",
	    "DELETE FROM component_types WHERE component=?1;",
	    "DELETE FROM component_ic_details WHERE component=?1;",
	    "DELETE FROM component_sources WHERE component=?1;",
	    "DELETE FROM component_empty WHERE component=?1;",
	    "DELETE FROM revision_component_states WHERE component=?1;",
	    "DELETE FROM revision_hidden_components WHERE component=?1;",
	    "DELETE FROM test_pad_outlines WHERE component=?1;",
	    "DELETE FROM deleted_components WHERE component=?1;",
	    "DELETE FROM component_offsets WHERE component=?1;",
	    "DELETE FROM component_sizes WHERE component=?1;",
	    "DELETE FROM aligned_pin_edges WHERE component=?1;",
	    "DELETE FROM component_packages WHERE component=?1;",
	    "DELETE FROM component_datasheets WHERE component=?1;",
	    "DELETE FROM selected_components WHERE component=?1;",
	    "DELETE FROM pad_connections WHERE owner_a=?1 OR owner_b=?1;",
	};
	for (const char *sql : kComponentTables) {
		if (!ExecuteNamedStatement(db, sql, original)) return false;
	}
	const std::string pinPrefix = original + ":";
	static const char *const kPinPrefixTables[] = {
	    "DELETE FROM renames WHERE type='pin' AND substr(original, 1, length(?1)) = ?1;",
	    "DELETE FROM pin_empty WHERE substr(pin, 1, length(?1)) = ?1;",
	    "DELETE FROM test_pad_shapes WHERE substr(pin, 1, length(?1)) = ?1;",
	    "DELETE FROM pin_deleted WHERE substr(pin, 1, length(?1)) = ?1;",
	    "DELETE FROM pin_nets WHERE substr(pin, 1, length(?1)) = ?1;",
	    "DELETE FROM revision_pin_nets WHERE substr(pin, 1, length(?1)) = ?1;",
	    "DELETE FROM pin_functions WHERE substr(pin, 1, length(?1)) = ?1;",
	    "DELETE FROM datasheet_pin_descriptions WHERE substr(pin, 1, length(?1)) = ?1;",
	    "DELETE FROM selected_pin WHERE substr(pin, 1, length(?1)) = ?1;",
	};
	for (const char *sql : kPinPrefixTables) {
		if (!ExecuteNamedStatement(db, sql, pinPrefix)) return false;
	}
	return true;
}

bool BoardState::PurgeComponentMetadata(const std::string &original) {
	const std::string pinPrefix = original + ":";
	auto startsWithPrefix = [&](const std::string &key) {
		return key.size() >= pinPrefix.size() && key.compare(0, pinPrefix.size(), pinPrefix) == 0;
	};
	auto erasePrefixMap = [&](std::unordered_map<std::string, std::string> &m) {
		for (auto it = m.begin(); it != m.end(); )
			it = startsWithPrefix(it->first) ? m.erase(it) : std::next(it);
	};
	auto erasePrefixSet = [&](std::unordered_set<std::string> &s) {
		for (auto it = s.begin(); it != s.end(); )
			it = startsWithPrefix(*it) ? s.erase(it) : std::next(it);
	};

	componentRenames.erase(original);
	if (componentMeasurements.erase(original)) ++measurementVersion;
	for (auto &entry : revisionComponentMeasurements) {
		if (entry.second.erase(original)) ++measurementVersion;
	}
	transistorDetails.erase(original);
	capacitorDielectrics.erase(original);
	componentMaxVoltages.erase(original);
	componentTolerances.erase(original);
	for (auto it = pinMaxVoltages.begin(); it != pinMaxVoltages.end(); )
		it = (it->first.first == original) ? pinMaxVoltages.erase(it) : std::next(it);
	componentTypes.erase(original);
	componentICDetails.erase(original);
	componentSources.erase(original);
	boardComponentStates.erase(original);
	const std::string revSuffix = "\x1f" + original;
	for (auto it = revisionComponentStates.begin(); it != revisionComponentStates.end(); ) {
		const auto &k = it->first;
		const bool match = k.size() >= revSuffix.size() &&
		                   k.compare(k.size() - revSuffix.size(), revSuffix.size(), revSuffix) == 0;
		it = match ? revisionComponentStates.erase(it) : std::next(it);
	}
	for (auto &entry : hiddenComponentsByRevision) entry.second.erase(original);
	testPadOutlines.erase(original);
	deletedComponents.erase(original);
	componentOffsets.erase(original);
	componentSizes.erase(original);
	pinAlignments.erase(original);
	componentPackages.erase(original);
	componentDatasheets.erase(original);
	selectedComponents.erase(original);
	for (auto it = padConnections.begin(); it != padConnections.end(); )
		it = (it->first.first == original || it->second.first == original) ? padConnections.erase(it) : std::next(it);
	for (auto it = resolvedPadConnections.begin(); it != resolvedPadConnections.end(); )
		it = (it->first.first.first == original || it->first.second.first == original)
		    ? resolvedPadConnections.erase(it) : std::next(it);
	erasePrefixMap(pinRenames);
	erasePrefixSet(pinEmpty);
	for (auto it = legacyTestPadShapes.begin(); it != legacyTestPadShapes.end(); )
		it = startsWithPrefix(it->first) ? legacyTestPadShapes.erase(it) : std::next(it);
	erasePrefixSet(pinDeleted);
	erasePrefixMap(pinNets);
	for (auto &entry : revisionPinNets) erasePrefixMap(entry.second);
	erasePrefixMap(pinFunctions);
	erasePrefixMap(datasheetPinDescriptions);
	if (startsWithPrefix(selectedPin)) selectedPin.clear();
	return true;
}

bool BoardState::CreateUserBGA(const UserBGA &bga, const std::vector<UserComponentPin> &pads) {
	if (!EnsureDatabase(true)) return false;
	if (!BoardStateSQLite::BeginSavepoint(sqldb, "user_footprint")) return false;
	const char *sql =
	    "INSERT INTO user_bga(name,x,y,rows,cols,pitch,ball_d,side,padding,revision) "
	    "SELECT ?1,?2,?3,?4,?5,?6,?7,?8,?9,?10 "
	    "WHERE NOT EXISTS (SELECT 1 FROM user_bga WHERE name=?1 COLLATE NOCASE) "
	    "AND NOT EXISTS (SELECT 1 FROM user_components WHERE name=?1 COLLATE NOCASE) "
	    "AND NOT EXISTS (SELECT 1 FROM user_component_pins WHERE comp=?1 COLLATE NOCASE);";
	auto stmt = Prepare(sqldb, sql);
	bool saved = stmt &&
	    BindText(stmt.get(), 1, bga.name) &&
	    sqlite3_bind_double(stmt.get(), 2, bga.x) == SQLITE_OK &&
	    sqlite3_bind_double(stmt.get(), 3, bga.y) == SQLITE_OK &&
	    sqlite3_bind_int(stmt.get(), 4, bga.rows) == SQLITE_OK &&
	    sqlite3_bind_int(stmt.get(), 5, bga.cols) == SQLITE_OK &&
	    sqlite3_bind_double(stmt.get(), 6, bga.pitch) == SQLITE_OK &&
	    sqlite3_bind_double(stmt.get(), 7, bga.ball_d) == SQLITE_OK &&
	    sqlite3_bind_int(stmt.get(), 8, bga.side) == SQLITE_OK &&
	    sqlite3_bind_double(stmt.get(), 9, bga.padding) == SQLITE_OK &&
	    BindText(stmt.get(), 10, bga.revision) &&
	    sqlite3_step(stmt.get()) == SQLITE_DONE &&
	    sqlite3_changes(sqldb) == 1;
	stmt.reset();
	saved = saved && InsertUserPads(sqldb, bga.name, pads);
	if (!BoardStateSQLite::FinishSavepoint(sqldb, "user_footprint", saved)) return false;
	userBGAs.push_back(bga);
	userComponentPins.insert(userComponentPins.end(), pads.begin(), pads.end());
	auto alignment = pinAlignments.find(bga.name);
	if (alignment != pinAlignments.end()) {
		for (const auto &pad : pads) alignment->second.erase(bga.name + ":" + pad.number);
		if (alignment->second.empty()) pinAlignments.erase(alignment);
	}
	return true;
}

bool BoardState::CreateUserComponent(const UserComponent &uc, const std::vector<UserComponentPin> &pads,
                                     EComponentType type, bool clearStaleMetadata) {
	if (!EnsureDatabase(true)) return false;
	if (!BoardStateSQLite::BeginSavepoint(sqldb, "user_footprint")) return false;
	bool success = (!clearStaleMetadata || PurgeComponentMetadataSQL(sqldb, uc.name)) &&
	               WriteUserComponent(sqldb, uc, false) && InsertUserPads(sqldb, uc.name, pads);
	if (success && type != kComponentTypeCount) {
		auto stmt = Prepare(sqldb, "INSERT OR REPLACE INTO component_types(component, type) VALUES(?, ?);");
		success = stmt && BindText(stmt.get(), 1, uc.name) &&
		          sqlite3_bind_int(stmt.get(), 2, static_cast<int>(type)) == SQLITE_OK &&
		          sqlite3_step(stmt.get()) == SQLITE_DONE;
	}
	if (!BoardStateSQLite::FinishSavepoint(sqldb, "user_footprint", success)) return false;
	if (clearStaleMetadata) PurgeComponentMetadata(uc.name);
	if (type != kComponentTypeCount) componentTypes[uc.name] = type;
	userComponents.push_back(uc);
	userComponentPins.insert(userComponentPins.end(), pads.begin(), pads.end());
	for (const auto &pad : pads) {
		auto alignment = pinAlignments.find(uc.name);
		if (alignment == pinAlignments.end()) break;
		alignment->second.erase(uc.name + ":" + pad.number);
		if (alignment->second.empty()) pinAlignments.erase(alignment);
	}
	return true;
}

bool BoardState::SaveUserPadSnapshot(const std::string &name, const std::vector<UserComponentPin> &pads) {
	if (!EnsureDatabase(true)) return false;
	if (!BoardStateSQLite::BeginSavepoint(sqldb, "pad_snapshot")) return false;
	const bool saved = InsertUserPads(sqldb, name, pads);
	if (!BoardStateSQLite::FinishSavepoint(sqldb, "pad_snapshot", saved)) return false;
	userComponentPins.insert(userComponentPins.end(), pads.begin(), pads.end());
	auto alignment = pinAlignments.find(name);
	if (alignment != pinAlignments.end()) {
		for (const auto &pad : pads) alignment->second.erase(name + ":" + pad.number);
		if (alignment->second.empty()) pinAlignments.erase(alignment);
	}
	return true;
}

bool BoardState::UpsertUserComponentPins(const std::vector<UserComponentPin> &pads) {
	if (pads.empty()) return true;
	if (!EnsureDatabase(true)) return false;
	if (!BoardStateSQLite::BeginSavepoint(sqldb, "user_pins_upsert")) return false;
	auto stmt = Prepare(sqldb,
	    "INSERT OR REPLACE INTO user_component_pins(comp, number, x, y, diameter) VALUES(?, ?, ?, ?, ?);");
	bool saved = static_cast<bool>(stmt);
	for (const auto &p : pads) {
		if (!saved) break;
		saved = WriteUserPad(stmt.get(), p);
	}
	stmt.reset();
	if (!BoardStateSQLite::FinishSavepoint(sqldb, "user_pins_upsert", saved)) return false;

	std::unordered_map<std::string, size_t> indexByKey;
	indexByKey.reserve(userComponentPins.size() + pads.size());
	for (size_t i = 0; i < userComponentPins.size(); ++i) {
		indexByKey[userComponentPins[i].comp_name + "\x1f" + userComponentPins[i].number] = i;
	}
	for (const auto &p : pads) {
		auto alignment = pinAlignments.find(p.comp_name);
		if (alignment != pinAlignments.end()) {
			alignment->second.erase(p.comp_name + ":" + p.number);
			if (alignment->second.empty()) pinAlignments.erase(alignment);
		}
		const std::string key = p.comp_name + "\x1f" + p.number;
		const auto it = indexByKey.find(key);
		if (it != indexByKey.end()) {
			userComponentPins[it->second] = p;
		} else {
			indexByKey[key] = userComponentPins.size();
			userComponentPins.push_back(p);
		}
	}
	return true;
}

bool BoardState::RemoveUserComponentPins(const std::string &comp_name, const std::vector<std::string> &numbers) {
	if (numbers.empty()) return true;
	if (!sqldb || readOnly) return false;
	if (!BoardStateSQLite::BeginSavepoint(sqldb, "user_pins_remove")) return false;
	auto stmt = Prepare(sqldb, "DELETE FROM user_component_pins WHERE comp=? AND number=?;");
	bool ok = static_cast<bool>(stmt);
	for (const auto &number : numbers) {
		if (!ok) break;
		sqlite3_reset(stmt.get());
		ok = BindText(stmt.get(), 1, comp_name) &&
		     BindText(stmt.get(), 2, number) &&
		     sqlite3_step(stmt.get()) == SQLITE_DONE;
	}
	stmt.reset();
	if (!BoardStateSQLite::FinishSavepoint(sqldb, "user_pins_remove", ok)) return false;

	std::unordered_set<std::string> removed(numbers.begin(), numbers.end());
	userComponentPins.erase(
	    std::remove_if(userComponentPins.begin(), userComponentPins.end(),
	        [&](const UserComponentPin &p) { return p.comp_name == comp_name && removed.count(p.number) != 0; }),
	    userComponentPins.end());
	return true;
}

bool BoardState::AddUserComponentPin(const UserComponentPin &p) {
	if ((!sqldb && !Open(true)) || !Init()) return false;
	static const char sql[] =
	    "INSERT OR REPLACE INTO user_component_pins(comp, number, x, y, diameter) VALUES(?, ?, ?, ?, ?);";
	sqlite3_stmt *stmt;
	if (sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
	const bool success = WriteUserPad(stmt, p);
	sqlite3_finalize(stmt);
	if (success) {
		auto alignment = pinAlignments.find(p.comp_name);
		if (alignment != pinAlignments.end()) {
			alignment->second.erase(p.comp_name + ":" + p.number);
			if (alignment->second.empty()) pinAlignments.erase(alignment);
		}
		auto it = std::find_if(userComponentPins.begin(), userComponentPins.end(),
		    [&](const UserComponentPin &up) { return up.comp_name == p.comp_name && up.number == p.number; });
		if (it != userComponentPins.end()) *it = p;
		else userComponentPins.push_back(p);
		return true;
	}
	return false;
}

bool BoardState::RemoveUserComponentPin(const std::string &comp_name, const std::string &number) {
	if (!sqldb) return false;
	static const char sql[] = "DELETE FROM user_component_pins WHERE comp=? AND number=?;";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, comp_name.c_str(), -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 2, number.c_str(), -1, SQLITE_TRANSIENT);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r == SQLITE_DONE) {
		userComponentPins.erase(
		    std::remove_if(userComponentPins.begin(), userComponentPins.end(),
		        [&](const UserComponentPin &p) { return p.comp_name == comp_name && p.number == number; }),
		    userComponentPins.end());
		return true;
	}
	return false;
}

static void EraseUserPads(std::vector<BoardState::UserComponentPin> &pads, const std::string &name) {
	pads.erase(std::remove_if(pads.begin(), pads.end(),
	    [&](const BoardState::UserComponentPin &pad) { return pad.comp_name == name; }), pads.end());
}

bool BoardState::RemoveAllUserComponentPins(const std::string &comp_name) {
	if (!ExecuteNamedStatement(sqldb, kDeleteUserPads, comp_name)) return false;
	EraseUserPads(userComponentPins, comp_name);
	return true;
}

bool BoardState::RemoveUserComponentWithPins(const std::string &name, bool bga) {
	if (!sqldb || sqlite3_exec(sqldb, "SAVEPOINT user_footprint;", nullptr, nullptr, nullptr) != SQLITE_OK) return false;
	if (!ExecuteNamedStatement(sqldb, bga ? "DELETE FROM user_bga WHERE name=?;" : kDeleteUserComponent, name) ||
	    sqlite3_changes(sqldb) != 1 ||
	    !ExecuteNamedStatement(sqldb, kDeleteUserPads, name) ||
	    sqlite3_exec(sqldb, "RELEASE user_footprint;", nullptr, nullptr, nullptr) != SQLITE_OK) {
		sqlite3_exec(sqldb, "ROLLBACK TO user_footprint; RELEASE user_footprint;", nullptr, nullptr, nullptr);
		return false;
	}
	if (bga) {
		userBGAs.erase(std::remove_if(userBGAs.begin(), userBGAs.end(),
		    [&](const UserBGA &entry) { return entry.name == name; }), userBGAs.end());
	} else {
		EraseUserComponent(userComponents, name);
	}
	EraseUserPads(userComponentPins, name);
	return true;
}

bool BoardState::LoadReferenceShapes() {
	referenceShapes.clear();
	auto stmt = Prepare(sqldb, "SELECT id,x,y,width,height,side,ellipse FROM reference_shapes;");
	if (!stmt) return false;
	int result;
	while ((result = sqlite3_step(stmt.get())) == SQLITE_ROW) {
		ReferenceShape shape;
		shape.x = sqlite3_column_double(stmt.get(), 1);
		shape.y = sqlite3_column_double(stmt.get(), 2);
		shape.width = sqlite3_column_double(stmt.get(), 3);
		shape.height = sqlite3_column_double(stmt.get(), 4);
		shape.side = sqlite3_column_int(stmt.get(), 5);
		shape.ellipse = sqlite3_column_int(stmt.get(), 6) != 0;
		referenceShapes[sqlite3_column_int64(stmt.get(), 0)] = shape;
	}
	return result == SQLITE_DONE;
}

bool BoardState::SaveReferenceShape(int64_t &id, const ReferenceShape &shape) {
	if (!std::isfinite(shape.x) || !std::isfinite(shape.y) || !std::isfinite(shape.width) ||
	    !std::isfinite(shape.height) || shape.width <= 0 || shape.height <= 0) return false;
	if ((!sqldb && !Open(true)) || !Init()) return false;
	sqlite3_stmt *stmt = nullptr;
	if (sqlite3_prepare_v2(sqldb, "INSERT OR REPLACE INTO reference_shapes(id,x,y,width,height,side,ellipse) VALUES(?,?,?,?,?,?,?);", -1, &stmt, nullptr) != SQLITE_OK) return false;
	bool ok = (id ? sqlite3_bind_int64(stmt, 1, id) : sqlite3_bind_null(stmt, 1)) == SQLITE_OK &&
	    sqlite3_bind_double(stmt, 2, shape.x) == SQLITE_OK && sqlite3_bind_double(stmt, 3, shape.y) == SQLITE_OK &&
	    sqlite3_bind_double(stmt, 4, shape.width) == SQLITE_OK && sqlite3_bind_double(stmt, 5, shape.height) == SQLITE_OK &&
	    sqlite3_bind_int(stmt, 6, shape.side) == SQLITE_OK && sqlite3_bind_int(stmt, 7, shape.ellipse) == SQLITE_OK &&
	    sqlite3_step(stmt) == SQLITE_DONE;
	sqlite3_finalize(stmt);
	if (!ok) return false;
	if (!id) id = sqlite3_last_insert_rowid(sqldb);
	referenceShapes[id] = shape;
	return true;
}

bool BoardState::DeleteReferenceShape(int64_t id) {
	if (!sqldb) return false;
	sqlite3_stmt *stmt = nullptr;
	if (sqlite3_prepare_v2(sqldb, "DELETE FROM reference_shapes WHERE id=?;", -1, &stmt, nullptr) != SQLITE_OK) return false;
	bool ok = sqlite3_bind_int64(stmt, 1, id) == SQLITE_OK && sqlite3_step(stmt) == SQLITE_DONE;
	sqlite3_finalize(stmt);
	if (ok) referenceShapes.erase(id);
	return ok;
}
