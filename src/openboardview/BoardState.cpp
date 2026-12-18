#include "platform.h" // Should be kept first
#include "BoardState.h"

#include <SDL.h>
#include "sqlite3.h"

#include <cmath>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>

void BoardState::SetFilename(const std::string &f) {
	filename = f;
}

namespace {
bool EnsureColumn(sqlite3 *db, const char *table, const char *column, const char *definition) {
	const std::string pragma = std::string("PRAGMA table_info(") + table + ");";
	sqlite3_stmt *stmt = nullptr;
	if (sqlite3_prepare_v2(db, pragma.c_str(), -1, &stmt, nullptr) != SQLITE_OK) return false;
	bool found = false;
	int result;
	while ((result = sqlite3_step(stmt)) == SQLITE_ROW) {
		const auto name = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 1));
		if (name && std::string(name) == column) found = true;
	}
	sqlite3_finalize(stmt);
	if (result != SQLITE_DONE) return false;
	if (found) return true;
	const std::string sql = std::string("ALTER TABLE ") + table + " ADD COLUMN " + column + " " + definition + ";";
	return sqlite3_exec(db, sql.c_str(), nullptr, nullptr, nullptr) == SQLITE_OK;
}
}

bool BoardState::Init() {
	if (!sqldb) return false;
	if (initialized) return true;
	sqlite3_stmt *version = nullptr;
	if (sqlite3_prepare_v2(sqldb, "PRAGMA user_version;", -1, &version, nullptr) != SQLITE_OK) return false;
	const int schema = sqlite3_step(version) == SQLITE_ROW ? sqlite3_column_int(version, 0) : -1;
	sqlite3_finalize(version);
	if (schema < 0) return false;
	if (schema >= 13) {
		initialized = true;
		return true;
	}
	if (sqlite3_exec(sqldb, "SAVEPOINT board_schema;", nullptr, nullptr, nullptr) != SQLITE_OK) return false;
	auto rollback = [this]() {
		SDL_LogError(SDL_LOG_CATEGORY_ERROR, "Could not migrate board state: %s", sqlite3_errmsg(sqldb));
		sqlite3_exec(sqldb, "ROLLBACK TO board_schema; RELEASE board_schema;", nullptr, nullptr, nullptr);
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
	if (sqlite3_exec(sqldb, "PRAGMA user_version=13; RELEASE board_schema;", nullptr, nullptr, nullptr) != SQLITE_OK)
		return rollback();
	initialized = true;
	return true;
}

std::string BoardState::DatabaseFilename(const std::string &filename) {
	std::string sqlfn = filename;
	auto pos          = sqlfn.rfind('.');
	if (pos != std::string::npos) sqlfn[pos] = '_';
	return sqlfn + ".sqlite3";
}

bool BoardState::Open(bool create) {
	const auto sqlfn = DatabaseFilename(filename);
	initialized = false;
	sqldb = nullptr;
	int flags = SQLITE_OPEN_READWRITE;
	if (create) flags |= SQLITE_OPEN_CREATE;

	int r = sqlite3_open_v2(sqlfn.c_str(), &sqldb, flags, nullptr);
	if (r != SQLITE_OK) {
		SDL_LogDebug(SDL_LOG_CATEGORY_APPLICATION, "BoardState database %s could not be opened: %s", sqlfn.c_str(), sqlite3_errmsg(sqldb));
		sqlite3_close(sqldb);
		sqldb = nullptr;
		return false;
	}
	return true;
}

bool BoardState::Load() {
	daughterboardOutlines.clear();
	padConnections.clear();
	resolvedPadConnections.clear();
	hiddenComponentsByRevision.clear();
	revisionPinNets.clear();
	deletedComponents.clear();
	bomParts.clear();
	// A board without a sidecar is readable even when the directory is read-only.
	std::error_code error;
	const bool exists = filesystem::exists(filesystem::u8path(DatabaseFilename(filename)), error);
	if (error) return false;
	if (!exists) return true;
	if (!Open(false)) return false;
	if (!Init()) return false;

	sqlite3_stmt *deleted;
	if (sqlite3_prepare_v2(sqldb, "SELECT component FROM deleted_components;", -1, &deleted, nullptr) != SQLITE_OK)
		return false;
	int result;
	while ((result = sqlite3_step(deleted)) == SQLITE_ROW)
		deletedComponents.emplace(reinterpret_cast<const char *>(sqlite3_column_text(deleted, 0)));
	sqlite3_finalize(deleted);
	if (result != SQLITE_DONE) return false;

	sqlite3_stmt *hidden;
	if (sqlite3_prepare_v2(sqldb, "SELECT revision, component FROM revision_hidden_components;", -1, &hidden, nullptr) != SQLITE_OK)
		return false;
	while ((result = sqlite3_step(hidden)) == SQLITE_ROW) {
		const auto revision = reinterpret_cast<const char *>(sqlite3_column_text(hidden, 0));
		const auto original = reinterpret_cast<const char *>(sqlite3_column_text(hidden, 1));
		hiddenComponentsByRevision[revision].emplace(original);
	}
	sqlite3_finalize(hidden);
	if (result != SQLITE_DONE) return false;

	sqlite3_stmt *pinOverrides;
	if (sqlite3_prepare_v2(sqldb, "SELECT revision, pin, net FROM revision_pin_nets JOIN board_revisions USING(revision);",
	                       -1, &pinOverrides, nullptr) != SQLITE_OK) return false;
	while ((result = sqlite3_step(pinOverrides)) == SQLITE_ROW) {
		const auto revision = reinterpret_cast<const char *>(sqlite3_column_text(pinOverrides, 0));
		const auto pin = reinterpret_cast<const char *>(sqlite3_column_text(pinOverrides, 1));
		const auto net = reinterpret_cast<const char *>(sqlite3_column_text(pinOverrides, 2));
		revisionPinNets[revision][pin] = net;
	}
	sqlite3_finalize(pinOverrides);
	if (result != SQLITE_DONE) return false;

	sqlite3_stmt *stmt;
	if (sqlite3_prepare_v2(sqldb, "SELECT owner_a, pin_a, owner_b, pin_b, resolved_net FROM pad_connections;",
	                       -1, &stmt, nullptr) != SQLITE_OK) return false;
	while ((result = sqlite3_step(stmt)) == SQLITE_ROW) {
		PadIdentity first{reinterpret_cast<const char *>(sqlite3_column_text(stmt, 0)),
		                  reinterpret_cast<const char *>(sqlite3_column_text(stmt, 1))};
		PadIdentity second{reinterpret_cast<const char *>(sqlite3_column_text(stmt, 2)),
		                   reinterpret_cast<const char *>(sqlite3_column_text(stmt, 3))};
		if (first == second) continue;
		const auto net = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 4));
		PadConnection connection{std::min(first, second), std::max(first, second)};
		if (net && *net) resolvedPadConnections.emplace(connection, net);
		else padConnections.insert(connection);
	}
	sqlite3_finalize(stmt);
	if (result != SQLITE_DONE) return false;

	static const char sql[] = "SELECT type, original, alias FROM renames;";
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) {
		SDL_LogError(SDL_LOG_CATEGORY_ERROR, "BoardState SELECT failed: %s", sqlite3_errmsg(sqldb));
		return false;
	}

	netRenames.clear();
	componentRenames.clear();
	pinRenames.clear();

	while ((r = sqlite3_step(stmt)) == SQLITE_ROW) {
		const char *type     = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 0));
		const char *original = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 1));
		const char *alias    = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 2));
		if (!type || !original || !alias) continue;

		std::string t(type);
		if (t == "net")
			netRenames[original] = alias;
		else if (t == "component")
			componentRenames[original] = alias;
		else if (t == "pin")
			pinRenames[original] = alias;
	}
	sqlite3_finalize(stmt);

	netMergeSurvivors.clear();
	if (sqlite3_prepare_v2(sqldb, "SELECT absorbed, survivor FROM net_merge_survivors;", -1, &stmt, nullptr) != SQLITE_OK)
		return false;
	while ((r = sqlite3_step(stmt)) == SQLITE_ROW) {
		netMergeSurvivors[reinterpret_cast<const char *>(sqlite3_column_text(stmt, 0))] =
		    reinterpret_cast<const char *>(sqlite3_column_text(stmt, 1));
	}
	sqlite3_finalize(stmt);
	if (r != SQLITE_DONE) return false;

	transistorDetails.clear();
	if (sqlite3_prepare_v2(sqldb, "SELECT component, subtype, r1, r2 FROM transistor_subtypes;", -1, &stmt, nullptr) == SQLITE_OK) {
		while (sqlite3_step(stmt) == SQLITE_ROW) {
			const char *component = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 0));
			const char *subtype = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 1));
			const char *r1 = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 2));
			const char *r2 = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 3));
			if (component && subtype) transistorDetails[component] = {subtype, r1 ? r1 : "", r2 ? r2 : ""};
		}
		sqlite3_finalize(stmt);
	}

	capacitorDielectrics.clear();
	if (sqlite3_prepare_v2(sqldb, "SELECT component, dielectric FROM capacitor_dielectrics;", -1, &stmt, nullptr) == SQLITE_OK) {
		while (sqlite3_step(stmt) == SQLITE_ROW) {
			const char *component = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 0));
			const char *dielectric = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 1));
			if (component && dielectric) capacitorDielectrics[component] = dielectric;
		}
		sqlite3_finalize(stmt);
	}

	componentMaxVoltages.clear();
	if (sqlite3_prepare_v2(sqldb, "SELECT component, volts FROM component_max_voltages;", -1, &stmt, nullptr) == SQLITE_OK) {
		while (sqlite3_step(stmt) == SQLITE_ROW) {
			const char *component = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 0));
			const double volts = sqlite3_column_double(stmt, 1);
			if (component && std::isfinite(volts) && volts > 0.0) componentMaxVoltages[component] = volts;
		}
		sqlite3_finalize(stmt);
	}

	componentTolerances.clear();
	if (sqlite3_prepare_v2(sqldb, "SELECT component, tolerance FROM component_tolerances;", -1, &stmt, nullptr) == SQLITE_OK) {
		while (sqlite3_step(stmt) == SQLITE_ROW) {
			const char *component = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 0));
			const char *tolerance = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 1));
			if (component && tolerance) componentTolerances[component] = tolerance;
		}
		sqlite3_finalize(stmt);
	}

	pinMaxVoltages.clear();
	if (sqlite3_prepare_v2(sqldb, "SELECT component, number, volts FROM pin_max_voltages;", -1, &stmt, nullptr) == SQLITE_OK) {
		while (sqlite3_step(stmt) == SQLITE_ROW) {
			const char *component = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 0));
			const char *number = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 1));
			const double volts = sqlite3_column_double(stmt, 2);
			if (component && number && std::isfinite(volts) && volts > 0.0) pinMaxVoltages[{component, number}] = volts;
		}
		sqlite3_finalize(stmt);
	}

	componentICDetails.clear();
	{
		static const char sql[] = "SELECT component, name, top_mark FROM component_ic_details;";
		sqlite3_stmt *detailStmt;
		r = sqlite3_prepare_v2(sqldb, sql, -1, &detailStmt, nullptr);
		if (r == SQLITE_OK) {
			while ((r = sqlite3_step(detailStmt)) == SQLITE_ROW) {
				const char *component = reinterpret_cast<const char *>(sqlite3_column_text(detailStmt, 0));
				const char *name = reinterpret_cast<const char *>(sqlite3_column_text(detailStmt, 1));
				const char *topMark = reinterpret_cast<const char *>(sqlite3_column_text(detailStmt, 2));
				if (component) componentICDetails[component] = {name ? name : "", topMark ? topMark : ""};
			}
			sqlite3_finalize(detailStmt);
		}
	}

	componentSources.clear();
	if (sqlite3_prepare_v2(sqldb, "SELECT component, manufacturer, part_number FROM component_sources;",
	                       -1, &stmt, nullptr) == SQLITE_OK) {
		while (sqlite3_step(stmt) == SQLITE_ROW) {
			const char *component = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 0));
			const char *manufacturer = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 1));
			const char *partNumber = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 2));
			if (component) componentSources[component] = {manufacturer ? manufacturer : "", partNumber ? partNumber : ""};
		}
		sqlite3_finalize(stmt);
	}

	{
		static const char msql[] = "SELECT component, value FROM measurements;";
		sqlite3_stmt *mstmt;
		r = sqlite3_prepare_v2(sqldb, msql, -1, &mstmt, nullptr);
		if (r == SQLITE_OK) {
			componentMeasurements.clear();
			while ((r = sqlite3_step(mstmt)) == SQLITE_ROW) {
				const char *comp = reinterpret_cast<const char *>(sqlite3_column_text(mstmt, 0));
				const char *val  = reinterpret_cast<const char *>(sqlite3_column_text(mstmt, 1));
				if (comp && val) componentMeasurements[comp] = val;
			}
			sqlite3_finalize(mstmt);
		}
	}

	{
		static const char tsql[] = "SELECT component, type FROM component_types;";
		sqlite3_stmt *tstmt;
		r = sqlite3_prepare_v2(sqldb, tsql, -1, &tstmt, nullptr);
		if (r == SQLITE_OK) {
			componentTypes.clear();
			while ((r = sqlite3_step(tstmt)) == SQLITE_ROW) {
				const char *comp = reinterpret_cast<const char *>(sqlite3_column_text(tstmt, 0));
				if (!comp) continue;
				int t = sqlite3_column_int(tstmt, 1);
				if (t >= 0 && t < kComponentTypeCount)
					componentTypes[comp] = (EComponentType)t;
			}
			sqlite3_finalize(tstmt);
		}
	}

	{
		static const char msql[] = "SELECT survivor, absorbed, dx, dy, angle, mirrored FROM component_merges;";
		sqlite3_stmt *mstmt;
		r = sqlite3_prepare_v2(sqldb, msql, -1, &mstmt, nullptr);
		if (r == SQLITE_OK) {
			componentMerges.clear();
			mergedComponentOffsets.clear();
			while ((r = sqlite3_step(mstmt)) == SQLITE_ROW) {
				const char *survivor = reinterpret_cast<const char *>(sqlite3_column_text(mstmt, 0));
				const char *absorbed = reinterpret_cast<const char *>(sqlite3_column_text(mstmt, 1));
				if (!survivor || !absorbed) continue;
				componentMerges.emplace_back(survivor, absorbed);
				auto &pose = mergedComponentOffsets[survivor];
				pose.dx = float(sqlite3_column_double(mstmt, 2));
				pose.dy = float(sqlite3_column_double(mstmt, 3));
				pose.angle = float(sqlite3_column_double(mstmt, 4));
				pose.mirrored = sqlite3_column_int(mstmt, 5) != 0;
			}
			sqlite3_finalize(mstmt);
		}
	}

	{
		sqlite3_stmt *splitStmt;
		testPadSplits.clear();
		if (sqlite3_prepare_v2(sqldb, "SELECT source, detached, pin, x, y, radius, retained_x, retained_y FROM test_pad_splits;",
		                      -1, &splitStmt, nullptr) == SQLITE_OK) {
			while (sqlite3_step(splitStmt) == SQLITE_ROW) {
				TestPadSplit split{reinterpret_cast<const char *>(sqlite3_column_text(splitStmt, 0)),
				                  reinterpret_cast<const char *>(sqlite3_column_text(splitStmt, 1)),
				                  reinterpret_cast<const char *>(sqlite3_column_text(splitStmt, 2)),
				                  float(sqlite3_column_double(splitStmt, 3)), float(sqlite3_column_double(splitStmt, 4)),
				                  float(sqlite3_column_double(splitStmt, 5)), float(sqlite3_column_double(splitStmt, 6)),
				                  float(sqlite3_column_double(splitStmt, 7))};
				testPadSplits.emplace(split.source, split);
			}
			sqlite3_finalize(splitStmt);
		}
	}

	{
		static const char vsql[] = "SELECT net, expected, actual FROM net_voltages;";
		sqlite3_stmt *vstmt;
		r = sqlite3_prepare_v2(sqldb, vsql, -1, &vstmt, nullptr);
		if (r == SQLITE_OK) {
			netVoltages.clear();
			while ((r = sqlite3_step(vstmt)) == SQLITE_ROW) {
				const char *net = reinterpret_cast<const char *>(sqlite3_column_text(vstmt, 0));
				if (!net) continue;
				NetVoltageEntry ve;
				if (sqlite3_column_type(vstmt, 1) != SQLITE_NULL) {
					ve.expected     = (float)sqlite3_column_double(vstmt, 1);
					ve.has_expected = true;
				}
				if (sqlite3_column_type(vstmt, 2) != SQLITE_NULL) {
					ve.actual     = (float)sqlite3_column_double(vstmt, 2);
					ve.has_actual = true;
				}
				if (ve.has_expected || ve.has_actual)
					netVoltages[net] = ve;
			}
			sqlite3_finalize(vstmt);
		}
	}

	{
		static const char esql[] = "SELECT component, state FROM component_empty;";
		sqlite3_stmt *estmt;
		r = sqlite3_prepare_v2(sqldb, esql, -1, &estmt, nullptr);
		if (r == SQLITE_OK) {
			boardComponentStates.clear();
			while ((r = sqlite3_step(estmt)) == SQLITE_ROW) {
				const char *comp = reinterpret_cast<const char *>(sqlite3_column_text(estmt, 0));
				const int state = sqlite3_column_int(estmt, 1);
				if (comp && (state == kRevisionEmpty || state == COPPER_BYPASSED))
					boardComponentStates[comp] = state;
			}
			sqlite3_finalize(estmt);
		}
	}

	{
		static const char rsql[] = "SELECT revision FROM board_revisions ORDER BY revision;";
		sqlite3_stmt *rstmt;
		r = sqlite3_prepare_v2(sqldb, rsql, -1, &rstmt, nullptr);
		if (r == SQLITE_OK) {
			revisions.clear();
			while ((r = sqlite3_step(rstmt)) == SQLITE_ROW) {
				const char *revision = reinterpret_cast<const char *>(sqlite3_column_text(rstmt, 0));
				if (revision) revisions.push_back(revision);
			}
			sqlite3_finalize(rstmt);
		}
	}

	{
		activeRevision.clear();
		static const char arsql[] = "SELECT revision FROM active_revision WHERE id=1;";
		sqlite3_stmt *arstmt;
		r = sqlite3_prepare_v2(sqldb, arsql, -1, &arstmt, nullptr);
		if (r == SQLITE_OK) {
			if (sqlite3_step(arstmt) == SQLITE_ROW) {
				const char *revision = reinterpret_cast<const char *>(sqlite3_column_text(arstmt, 0));
				if (revision) activeRevision = revision;
			}
			sqlite3_finalize(arstmt);
		}
	}

	{
		static const char rcssql[] = "SELECT revision, component, state FROM revision_component_states;";
		sqlite3_stmt *rcstmt;
		r = sqlite3_prepare_v2(sqldb, rcssql, -1, &rcstmt, nullptr);
		if (r == SQLITE_OK) {
			revisionComponentStates.clear();
			while ((r = sqlite3_step(rcstmt)) == SQLITE_ROW) {
				const char *revision = reinterpret_cast<const char *>(sqlite3_column_text(rcstmt, 0));
				const char *component = reinterpret_cast<const char *>(sqlite3_column_text(rcstmt, 1));
				int state = sqlite3_column_int(rcstmt, 2);
				if (revision && component && state >= kRevisionPopulated && state <= COPPER_BYPASSED)
					revisionComponentStates[RevisionComponentKey(revision, component)] = state;
			}
			sqlite3_finalize(rcstmt);
		}
	}

	{
		revisionComponentMeasurements.clear();
		static const char sql[] = "SELECT revision, component, value FROM revision_component_measurements "
		                          "JOIN board_revisions USING(revision);";
		if (sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr) == SQLITE_OK) {
			while (sqlite3_step(stmt) == SQLITE_ROW) {
				const char *revision = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 0));
				const char *component = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 1));
				const char *value = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 2));
				if (revision && component && value && *value)
					revisionComponentMeasurements[revision][component] = value;
			}
			sqlite3_finalize(stmt);
		}
	}

	{
		static const char pesql[] = "SELECT pin FROM pin_empty;";
		sqlite3_stmt *pestmt;
		r = sqlite3_prepare_v2(sqldb, pesql, -1, &pestmt, nullptr);
		if (r == SQLITE_OK) {
			pinEmpty.clear();
			while ((r = sqlite3_step(pestmt)) == SQLITE_ROW) {
				const char *pin = reinterpret_cast<const char *>(sqlite3_column_text(pestmt, 0));
				if (pin) pinEmpty.insert(pin);
			}
			sqlite3_finalize(pestmt);
		}
	}

	{
		static const char sql[] = "SELECT component, shape, 0 FROM test_pad_outlines"
		                          " UNION ALL SELECT pin, shape, 1 FROM test_pad_shapes;";
		sqlite3_stmt *stmt;
		testPadOutlines.clear();
		legacyTestPadShapes.clear();
		r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
		if (r == SQLITE_OK) {
			while ((r = sqlite3_step(stmt)) == SQLITE_ROW) {
				const char *key = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 0));
				int shape = sqlite3_column_int(stmt, 1);
				if (!key || (shape != kTestPadOutlineCircle && shape != kTestPadOutlineSquare)) continue;
				auto &shapes = sqlite3_column_int(stmt, 2) ? legacyTestPadShapes : testPadOutlines;
				shapes[key] = static_cast<TestPadOutline>(shape);
			}
			sqlite3_finalize(stmt);
		}
	}

	{
		static const char pdsql[] = "SELECT pin FROM pin_deleted;";
		sqlite3_stmt *pdstmt;
		r = sqlite3_prepare_v2(sqldb, pdsql, -1, &pdstmt, nullptr);
		if (r == SQLITE_OK) {
			pinDeleted.clear();
			while ((r = sqlite3_step(pdstmt)) == SQLITE_ROW) {
				const char *pin = reinterpret_cast<const char *>(sqlite3_column_text(pdstmt, 0));
				if (pin) pinDeleted.insert(pin);
			}
			sqlite3_finalize(pdstmt);
		}
	}

	{
		static const char cosql[] = "SELECT component, dx, dy, angle, mirrored FROM component_offsets;";
		sqlite3_stmt *costmt;
		r = sqlite3_prepare_v2(sqldb, cosql, -1, &costmt, nullptr);
		if (r == SQLITE_OK) {
			componentOffsets.clear();
			while ((r = sqlite3_step(costmt)) == SQLITE_ROW) {
				const char *comp = reinterpret_cast<const char *>(sqlite3_column_text(costmt, 0));
				if (!comp) continue;
				ComponentOffset off;
				off.dx    = (float)sqlite3_column_double(costmt, 1);
				off.dy    = (float)sqlite3_column_double(costmt, 2);
				off.angle = (float)sqlite3_column_double(costmt, 3);
				off.mirrored = sqlite3_column_int(costmt, 4) != 0;
				componentOffsets[comp] = off;
			}
			sqlite3_finalize(costmt);
		}
	}
	{
		static const char sql[] = "SELECT component, w, h, outline_only, pin_scale, fixed_pins, pin_layout_w, pin_layout_h FROM component_sizes;";
		sqlite3_stmt *stmt;
		if (sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr) == SQLITE_OK) {
			componentSizes.clear();
			while (sqlite3_step(stmt) == SQLITE_ROW) {
				const char *name = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 0));
				if (!name) continue;
				auto &size = componentSizes[name];
				size.w = (float)sqlite3_column_double(stmt, 1);
				size.h = (float)sqlite3_column_double(stmt, 2);
				size.outlineOnly = sqlite3_column_int(stmt, 3) != 0;
				size.fixedPins = sqlite3_column_int(stmt, 5) != 0;
				size.pinScale = (float)sqlite3_column_double(stmt, 4);
				size.pinLayoutW = (float)sqlite3_column_double(stmt, 6);
				size.pinLayoutH = (float)sqlite3_column_double(stmt, 7);
			}
			sqlite3_finalize(stmt);
		}
	}
	pinAlignments.clear();
	{
		static const char sql[] = "SELECT component, pin, edge, u, v, radius FROM aligned_pin_edges WHERE edge BETWEEN 0 AND 4;";
		sqlite3_stmt *stmt;
		if (sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr) == SQLITE_OK) {
			while (sqlite3_step(stmt) == SQLITE_ROW) {
				const char *component = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 0));
				const char *pin = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 1));
				if (!component || !pin) continue;
				auto &pad = pinAlignments[component][pin];
				pad.edge = sqlite3_column_int(stmt, 2);
				pad.u = static_cast<float>(sqlite3_column_double(stmt, 3));
				pad.v = static_cast<float>(sqlite3_column_double(stmt, 4));
				pad.radius = static_cast<float>(sqlite3_column_double(stmt, 5));
			}
			sqlite3_finalize(stmt);
		}
	}
	{
		static const char sql[] = "SELECT component, package FROM component_packages;";
		sqlite3_stmt *stmt;
		if (sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr) == SQLITE_OK) {
			componentPackages.clear();
			while (sqlite3_step(stmt) == SQLITE_ROW) {
				const char *name = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 0));
				const char *package = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 1));
				if (name && package) componentPackages[name] = package;
			}
			sqlite3_finalize(stmt);
		}
	}

	{
		static const char pnsql[] = "SELECT pin, net FROM pin_nets;";
		sqlite3_stmt *pnstmt;
		r = sqlite3_prepare_v2(sqldb, pnsql, -1, &pnstmt, nullptr);
		if (r == SQLITE_OK) {
			pinNets.clear();
			while ((r = sqlite3_step(pnstmt)) == SQLITE_ROW) {
				const char *pin = reinterpret_cast<const char *>(sqlite3_column_text(pnstmt, 0));
				const char *net = reinterpret_cast<const char *>(sqlite3_column_text(pnstmt, 1));
				if (pin && net) pinNets[pin] = net;
			}
			sqlite3_finalize(pnstmt);
		}
	}

	{
		static const char pfsql[] = "SELECT pin, function FROM pin_functions;";
		sqlite3_stmt *pfstmt;
		r = sqlite3_prepare_v2(sqldb, pfsql, -1, &pfstmt, nullptr);
		if (r == SQLITE_OK) {
			pinFunctions.clear();
			while ((r = sqlite3_step(pfstmt)) == SQLITE_ROW) {
				const char *pin  = reinterpret_cast<const char *>(sqlite3_column_text(pfstmt, 0));
				const char *func = reinterpret_cast<const char *>(sqlite3_column_text(pfstmt, 1));
				if (pin && func) pinFunctions[pin] = func;
			}
			sqlite3_finalize(pfstmt);
		}
	}

	{
		static const char dssql[] = "SELECT component, path FROM component_datasheets;";
		sqlite3_stmt *dsstmt;
		r = sqlite3_prepare_v2(sqldb, dssql, -1, &dsstmt, nullptr);
		if (r == SQLITE_OK) {
			componentDatasheets.clear();
			while ((r = sqlite3_step(dsstmt)) == SQLITE_ROW) {
				const char *component = reinterpret_cast<const char *>(sqlite3_column_text(dsstmt, 0));
				const char *path = reinterpret_cast<const char *>(sqlite3_column_text(dsstmt, 1));
				if (component && path) componentDatasheets[component] = path;
			}
			sqlite3_finalize(dsstmt);
		}
	}

	{
		static const char dpsql[] = "SELECT pin, description FROM datasheet_pin_descriptions;";
		sqlite3_stmt *dpstmt;
		r = sqlite3_prepare_v2(sqldb, dpsql, -1, &dpstmt, nullptr);
		if (r == SQLITE_OK) {
			datasheetPinDescriptions.clear();
			while ((r = sqlite3_step(dpstmt)) == SQLITE_ROW) {
				const char *pin = reinterpret_cast<const char *>(sqlite3_column_text(dpstmt, 0));
				const char *description = reinterpret_cast<const char *>(sqlite3_column_text(dpstmt, 1));
				if (pin && description) datasheetPinDescriptions[pin] = description;
			}
			sqlite3_finalize(dpstmt);
		}
	}

	{
		static const char ucsql[] = "SELECT name, x, y, w, h, side, revision FROM user_components;";
		sqlite3_stmt *ucstmt;
		r = sqlite3_prepare_v2(sqldb, ucsql, -1, &ucstmt, nullptr);
		if (r == SQLITE_OK) {
			userComponents.clear();
			while ((r = sqlite3_step(ucstmt)) == SQLITE_ROW) {
				const char *name = reinterpret_cast<const char *>(sqlite3_column_text(ucstmt, 0));
				if (!name) continue;
				UserComponent uc;
				uc.name = name;
				uc.x    = (float)sqlite3_column_double(ucstmt, 1);
				uc.y    = (float)sqlite3_column_double(ucstmt, 2);
				uc.w    = (float)sqlite3_column_double(ucstmt, 3);
				uc.h    = (float)sqlite3_column_double(ucstmt, 4);
				uc.side = sqlite3_column_int(ucstmt, 5);
				const char *revision = reinterpret_cast<const char *>(sqlite3_column_text(ucstmt, 6));
				if (revision) uc.revision = revision;
				userComponents.push_back(uc);
			}
			sqlite3_finalize(ucstmt);
		}
	}

	{
		static const char bgasql[] = "SELECT name, x, y, rows, cols, pitch, ball_d, side, padding, revision FROM user_bga;";
		sqlite3_stmt *bgastmt;
		r = sqlite3_prepare_v2(sqldb, bgasql, -1, &bgastmt, nullptr);
		if (r == SQLITE_OK) {
			userBGAs.clear();
			while ((r = sqlite3_step(bgastmt)) == SQLITE_ROW) {
				const char *name = reinterpret_cast<const char *>(sqlite3_column_text(bgastmt, 0));
				if (!name) continue;
				UserBGA bga;
				bga.name    = name;
				bga.x       = (float)sqlite3_column_double(bgastmt, 1);
				bga.y       = (float)sqlite3_column_double(bgastmt, 2);
				bga.rows    = sqlite3_column_int(bgastmt, 3);
				bga.cols    = sqlite3_column_int(bgastmt, 4);
				bga.pitch   = (float)sqlite3_column_double(bgastmt, 5);
				bga.ball_d  = (float)sqlite3_column_double(bgastmt, 6);
				bga.side    = sqlite3_column_int(bgastmt, 7);
				bga.padding = (float)sqlite3_column_double(bgastmt, 8);
				const char *revision = reinterpret_cast<const char *>(sqlite3_column_text(bgastmt, 9));
				if (revision) bga.revision = revision;
				userBGAs.push_back(bga);
			}
			sqlite3_finalize(bgastmt);
		}
	}

	{
		static const char ucpsql[] = "SELECT comp, number, x, y, diameter FROM user_component_pins;";
		sqlite3_stmt *ucpstmt;
		r = sqlite3_prepare_v2(sqldb, ucpsql, -1, &ucpstmt, nullptr);
		if (r == SQLITE_OK) {
			userComponentPins.clear();
			while ((r = sqlite3_step(ucpstmt)) == SQLITE_ROW) {
				const char *comp = reinterpret_cast<const char *>(sqlite3_column_text(ucpstmt, 0));
				const char *num  = reinterpret_cast<const char *>(sqlite3_column_text(ucpstmt, 1));
				if (!comp || !num) continue;
				UserComponentPin p;
				p.comp_name = comp;
				p.number    = num;
				p.x         = (float)sqlite3_column_double(ucpstmt, 2);
				p.y         = (float)sqlite3_column_double(ucpstmt, 3);
				p.diameter  = (float)sqlite3_column_double(ucpstmt, 4);
				userComponentPins.push_back(p);
			}
			sqlite3_finalize(ucpstmt);
		}
	}

	{
		static const char vssql[] = "SELECT scale, dx, dy, rotation, side FROM view_state WHERE id=1;";
		sqlite3_stmt *vsstmt;
		r = sqlite3_prepare_v2(sqldb, vssql, -1, &vsstmt, nullptr);
		if (r == SQLITE_OK) {
			viewState = ViewState{};
			if (sqlite3_step(vsstmt) == SQLITE_ROW) {
				viewState.valid    = true;
				viewState.scale    = (float)sqlite3_column_double(vsstmt, 0);
				viewState.dx       = (float)sqlite3_column_double(vsstmt, 1);
				viewState.dy       = (float)sqlite3_column_double(vsstmt, 2);
				viewState.rotation = sqlite3_column_int(vsstmt, 3);
				viewState.side     = sqlite3_column_int(vsstmt, 4);
			}
			sqlite3_finalize(vsstmt);
		}
	}

	{
		static const char scsql[] = "SELECT component FROM selected_components;";
		sqlite3_stmt *scstmt;
		r = sqlite3_prepare_v2(sqldb, scsql, -1, &scstmt, nullptr);
		if (r == SQLITE_OK) {
			selectedComponents.clear();
			while ((r = sqlite3_step(scstmt)) == SQLITE_ROW) {
				const char *comp = reinterpret_cast<const char *>(sqlite3_column_text(scstmt, 0));
				if (comp) selectedComponents.insert(comp);
			}
			sqlite3_finalize(scstmt);
		}
	}

	{
		static const char spsql[] = "SELECT pin FROM selected_pin WHERE id=1;";
		sqlite3_stmt *spstmt;
		r = sqlite3_prepare_v2(sqldb, spsql, -1, &spstmt, nullptr);
		if (r == SQLITE_OK) {
			selectedPin.clear();
			if (sqlite3_step(spstmt) == SQLITE_ROW) {
				const char *pin = reinterpret_cast<const char *>(sqlite3_column_text(spstmt, 0));
				if (pin) selectedPin = pin;
			}
			sqlite3_finalize(spstmt);
		}
	}

	return LoadBOM() && LoadDaughterboardOutlines() && LoadReferenceShapes();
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
	if (!sqldb) return true;
	int r = sqlite3_close(sqldb);
	if (r != SQLITE_OK) return false;
	sqldb = nullptr;
	initialized = false;
	return r == SQLITE_OK;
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
	if (original.empty() || !sqldb || std::find(revisions.begin(), revisions.end(), revision) == revisions.end()) return false;

	const char *sql = value.empty()
	    ? "DELETE FROM revision_component_measurements WHERE revision=?1 AND component=?2;"
	    : "INSERT OR REPLACE INTO revision_component_measurements(revision, component, value) "
	      "SELECT revision, ?2, ?3 FROM board_revisions WHERE revision=?1;";
	sqlite3_stmt *stmt;
	if (sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
	int r = sqlite3_bind_text(stmt, 1, revision.c_str(), -1, SQLITE_TRANSIENT);
	if (r == SQLITE_OK) r = sqlite3_bind_text(stmt, 2, original.c_str(), -1, SQLITE_TRANSIENT);
	if (r == SQLITE_OK && !value.empty()) r = sqlite3_bind_text(stmt, 3, value.c_str(), -1, SQLITE_TRANSIENT);
	if (r == SQLITE_OK) r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r != SQLITE_DONE || (!value.empty() && sqlite3_changes(sqldb) == 0)) return false;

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
	if ((!sqldb && !Open(true)) || !Init()) return false;
	if (sqlite3_exec(sqldb, "SAVEPOINT component_identity;", nullptr, nullptr, nullptr) != SQLITE_OK) return false;

	const auto previousAlias = componentRenames.find(original);
	const std::string oldAlias = previousAlias == componentRenames.end() ? "" : previousAlias->second;
	const auto previousType = componentTypes.find(original);
	const auto oldType = previousType == componentTypes.end() ? kComponentTypeCount : previousType->second;
	const std::string oldValue = GetAssignedComponentMeasurement(original, revision);
	const bool saved = (!rename || (alias.empty() ? RemoveComponentRename(original) : SetComponentRename(original, alias))) &&
	                   (!reclassify || (type == kComponentTypeCount ? RemoveComponentType(original) : SetComponentType(original, type))) &&
	                   (!value || SetComponentMeasurement(original, *value, revision));
	if (saved && sqlite3_exec(sqldb, "RELEASE component_identity;", nullptr, nullptr, nullptr) == SQLITE_OK) return true;

	sqlite3_exec(sqldb, "ROLLBACK TO component_identity; RELEASE component_identity;", nullptr, nullptr, nullptr);
	if (rename) {
		if (oldAlias.empty()) componentRenames.erase(original);
		else componentRenames[original] = oldAlias;
	}
	if (reclassify) {
		if (oldType == kComponentTypeCount) componentTypes.erase(original);
		else componentTypes[original] = oldType;
	}
	if (value) {
		auto &measurements = revision.empty() ? componentMeasurements : revisionComponentMeasurements[revision];
		if (oldValue.empty()) measurements.erase(original);
		else measurements[original] = oldValue;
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
	if (!sqldb && !Open(true)) return false;
	if (!Init()) return false;

	NetVoltageEntry &ve = netVoltages[original];
	if (set_expected) { ve.expected = expected; ve.has_expected = true; }
	if (set_actual)   { ve.actual   = actual;   ve.has_actual   = true; }

	const char *sql = "INSERT OR REPLACE INTO net_voltages(net, expected, actual) VALUES(?, ?, ?);";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;

	sqlite3_bind_text(stmt, 1, original.c_str(), -1, SQLITE_TRANSIENT);
	if (ve.has_expected) sqlite3_bind_double(stmt, 2, ve.expected);
	else                 sqlite3_bind_null(stmt, 2);
	if (ve.has_actual)   sqlite3_bind_double(stmt, 3, ve.actual);
	else                 sqlite3_bind_null(stmt, 3);

	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	return r == SQLITE_DONE;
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
	if (!sqldb && !Open(true)) return false;
	if (!Init()) return false;

	// Explicit user pads are stored in absolute board coordinates. Advance them
	// with the offset so they still match the footprint when it is reconstructed.
	const bool merged = mergedComponentOffsets.count(comp_original) != 0;
	const auto old = GetFootprintOffset(comp_original);
	const float dx = offset.dx - old.dx, dy = offset.dy - old.dy;
	// A reflection reverses the old rotation when composing the change of orientation.
	const bool reflect = offset.mirrored != old.mirrored;
	const float radians = (offset.angle - (reflect ? -old.angle : old.angle)) * std::acos(-1.f) / 180.f;
	const float cosine = std::cos(radians), sine = std::sin(radians);
	const bool hasPads = !merged && std::any_of(userComponentPins.begin(), userComponentPins.end(),
	    [&](const UserComponentPin &pad) { return pad.comp_name == comp_original; });

	if (hasPads && sqlite3_exec(sqldb, "SAVEPOINT component_transform;", nullptr, nullptr, nullptr) != SQLITE_OK)
		return false;
	const char *sql = merged ? "UPDATE component_merges SET dx=?2, dy=?3, angle=?4, mirrored=?5 WHERE survivor=?1;"
	                         : "INSERT OR REPLACE INTO component_offsets(component, dx, dy, angle, mirrored) VALUES(?, ?, ?, ?, ?);";
	sqlite3_stmt *stmt = nullptr;
	bool saved = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr) == SQLITE_OK;
	if (saved) {
		sqlite3_bind_text(stmt, 1, comp_original.c_str(), -1, SQLITE_TRANSIENT);
		sqlite3_bind_double(stmt, 2, offset.dx);
		sqlite3_bind_double(stmt, 3, offset.dy);
		sqlite3_bind_double(stmt, 4, offset.angle);
		sqlite3_bind_int(stmt, 5, offset.mirrored);
		saved = sqlite3_step(stmt) == SQLITE_DONE && (!merged || sqlite3_changes(sqldb) == 1);
	}
	sqlite3_finalize(stmt);

	if (hasPads) {
		std::vector<std::pair<UserComponentPin *, UserComponentPin>> updates;
		if (saved) {
			static const char padSql[] = "UPDATE user_component_pins SET x=?, y=? WHERE comp=? AND number=?;";
			stmt = nullptr;
			saved = sqlite3_prepare_v2(sqldb, padSql, -1, &stmt, nullptr) == SQLITE_OK;
			for (auto &pad : userComponentPins) {
				if (!saved) break;
				if (pad.comp_name != comp_original) continue;
				const float x = reflect ? pivotX - pad.x : pad.x - pivotX, y = pad.y - pivotY;
				auto updated = pad;
				updated.x = pivotX + x * cosine - y * sine + dx;
				updated.y = pivotY + x * sine + y * cosine + dy;
				sqlite3_reset(stmt);
				sqlite3_bind_double(stmt, 1, updated.x);
				sqlite3_bind_double(stmt, 2, updated.y);
				sqlite3_bind_text(stmt, 3, pad.comp_name.c_str(), -1, SQLITE_TRANSIENT);
				sqlite3_bind_text(stmt, 4, pad.number.c_str(), -1, SQLITE_TRANSIENT);
				saved = sqlite3_step(stmt) == SQLITE_DONE && sqlite3_changes(sqldb) == 1;
				updates.emplace_back(&pad, std::move(updated));
			}
			sqlite3_finalize(stmt);
		}
		if (!saved || sqlite3_exec(sqldb, "RELEASE component_transform;", nullptr, nullptr, nullptr) != SQLITE_OK) {
			sqlite3_exec(sqldb, "ROLLBACK TO component_transform; RELEASE component_transform;", nullptr, nullptr, nullptr);
			return false;
		}
		for (auto &update : updates) *update.first = std::move(update.second);
	}
	if (saved) (merged ? mergedComponentOffsets : componentOffsets)[comp_original] = offset;
	return saved;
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
	if (!sqldb && !Open(true)) return false;
	if (!Init()) return false;

	sqlite3_exec(sqldb, "DELETE FROM selected_components;", nullptr, 0, nullptr);
	{
		static const char sql[] = "INSERT OR REPLACE INTO selected_components(component) VALUES(?);";
		sqlite3_stmt *stmt;
		if (sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr) == SQLITE_OK) {
			for (auto &comp : components) {
				sqlite3_bind_text(stmt, 1, comp.c_str(), -1, SQLITE_TRANSIENT);
				sqlite3_step(stmt);
				sqlite3_reset(stmt);
			}
			sqlite3_finalize(stmt);
		}
	}

	if (pin.empty()) {
		sqlite3_exec(sqldb, "DELETE FROM selected_pin;", nullptr, 0, nullptr);
	} else {
		static const char sql[] = "INSERT OR REPLACE INTO selected_pin(id, pin) VALUES(1, ?);";
		sqlite3_stmt *stmt;
		if (sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr) == SQLITE_OK) {
			sqlite3_bind_text(stmt, 1, pin.c_str(), -1, SQLITE_TRANSIENT);
			sqlite3_step(stmt);
			sqlite3_finalize(stmt);
		}
	}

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
	sqlite3_bind_text(stmt, 1, p.comp_name.c_str(), -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 2, p.number.c_str(), -1, SQLITE_TRANSIENT);
	sqlite3_bind_double(stmt, 3, p.x);
	sqlite3_bind_double(stmt, 4, p.y);
	sqlite3_bind_double(stmt, 5, p.diameter);
	return sqlite3_step(stmt) == SQLITE_DONE;
}

static bool InsertUserPads(sqlite3 *db, const std::string &name, const std::vector<BoardState::UserComponentPin> &pads) {
	if (pads.empty()) return true;
	sqlite3_stmt *stmt = nullptr;
	const char *sql = "INSERT INTO user_component_pins(comp, number, x, y, diameter) VALUES(?, ?, ?, ?, ?);";
	bool saved = sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) == SQLITE_OK;
	for (const auto &pad : pads) {
		if (!saved) break;
		saved = pad.comp_name == name && WriteUserPad(stmt, pad);
	}
	sqlite3_finalize(stmt);
	return saved;
}

bool BoardState::CreateUserBGA(const UserBGA &bga, const std::vector<UserComponentPin> &pads) {
	if ((!sqldb && !Open(true)) || !Init()) return false;
	if (sqlite3_exec(sqldb, "SAVEPOINT user_footprint;", nullptr, nullptr, nullptr) != SQLITE_OK) return false;
	const char *sql = "INSERT INTO user_bga(name,x,y,rows,cols,pitch,ball_d,side,padding,revision) "
	                  "VALUES(?,?,?,?,?,?,?,?,?,?);";
	sqlite3_stmt *stmt = nullptr;
	bool saved = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr) == SQLITE_OK;
	if (saved) {
		sqlite3_bind_text(stmt, 1, bga.name.c_str(), -1, SQLITE_TRANSIENT);
		sqlite3_bind_double(stmt, 2, bga.x);
		sqlite3_bind_double(stmt, 3, bga.y);
		sqlite3_bind_int(stmt, 4, bga.rows);
		sqlite3_bind_int(stmt, 5, bga.cols);
		sqlite3_bind_double(stmt, 6, bga.pitch);
		sqlite3_bind_double(stmt, 7, bga.ball_d);
		sqlite3_bind_int(stmt, 8, bga.side);
		sqlite3_bind_double(stmt, 9, bga.padding);
		sqlite3_bind_text(stmt, 10, bga.revision.c_str(), -1, SQLITE_TRANSIENT);
		saved = sqlite3_step(stmt) == SQLITE_DONE;
	}
	sqlite3_finalize(stmt);
	if (!saved || !InsertUserPads(sqldb, bga.name, pads) ||
	    sqlite3_exec(sqldb, "RELEASE user_footprint;", nullptr, nullptr, nullptr) != SQLITE_OK) {
		sqlite3_exec(sqldb, "ROLLBACK TO user_footprint; RELEASE user_footprint;", nullptr, nullptr, nullptr);
		return false;
	}
	userBGAs.push_back(bga);
	userComponentPins.insert(userComponentPins.end(), pads.begin(), pads.end());
	return true;
}

bool BoardState::CreateUserComponent(const UserComponent &uc, const std::vector<UserComponentPin> &pads, EComponentType type) {
	if ((!sqldb && !Open(true)) || !Init()) return false;
	if (sqlite3_exec(sqldb, "SAVEPOINT user_footprint;", nullptr, nullptr, nullptr) != SQLITE_OK) return false;
	bool success = WriteUserComponent(sqldb, uc, false) && InsertUserPads(sqldb, uc.name, pads);
	auto previous = componentTypes.find(uc.name);
	const auto oldType = previous == componentTypes.end() ? kComponentTypeCount : previous->second;
	if (success && type != kComponentTypeCount) success = SetComponentType(uc.name, type);
	if (!success || sqlite3_exec(sqldb, "RELEASE user_footprint;", nullptr, nullptr, nullptr) != SQLITE_OK) {
		sqlite3_exec(sqldb, "ROLLBACK TO user_footprint; RELEASE user_footprint;", nullptr, nullptr, nullptr);
		if (type != kComponentTypeCount) {
			if (oldType == kComponentTypeCount) componentTypes.erase(uc.name);
			else componentTypes[uc.name] = oldType;
		}
		return false;
	}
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
	if ((!sqldb && !Open(true)) || !Init()) return false;
	if (sqlite3_exec(sqldb, "SAVEPOINT pad_snapshot;", nullptr, nullptr, nullptr) != SQLITE_OK) return false;
	if (!InsertUserPads(sqldb, name, pads) ||
	    sqlite3_exec(sqldb, "RELEASE pad_snapshot;", nullptr, nullptr, nullptr) != SQLITE_OK) {
		sqlite3_exec(sqldb, "ROLLBACK TO pad_snapshot; RELEASE pad_snapshot;", nullptr, nullptr, nullptr);
		return false;
	}
	userComponentPins.insert(userComponentPins.end(), pads.begin(), pads.end());
	auto alignment = pinAlignments.find(name);
	if (alignment != pinAlignments.end()) {
		for (const auto &pad : pads) alignment->second.erase(name + ":" + pad.number);
		if (alignment->second.empty()) pinAlignments.erase(alignment);
	}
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
	sqlite3_stmt *stmt = nullptr;
	if (sqlite3_prepare_v2(sqldb, "SELECT id,x,y,width,height,side,ellipse FROM reference_shapes;", -1, &stmt, nullptr) != SQLITE_OK) return false;
	int result;
	while ((result = sqlite3_step(stmt)) == SQLITE_ROW) {
		ReferenceShape shape;
		shape.x = sqlite3_column_double(stmt, 1);
		shape.y = sqlite3_column_double(stmt, 2);
		shape.width = sqlite3_column_double(stmt, 3);
		shape.height = sqlite3_column_double(stmt, 4);
		shape.side = sqlite3_column_int(stmt, 5);
		shape.ellipse = sqlite3_column_int(stmt, 6) != 0;
		referenceShapes[sqlite3_column_int64(stmt, 0)] = shape;
	}
	sqlite3_finalize(stmt);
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
