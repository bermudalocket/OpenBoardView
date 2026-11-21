#include "BoardState.h"

#include <SDL.h>
#include "sqlite3.h"

void BoardState::SetFilename(const std::string &f) {
	filename = f;
}

bool BoardState::Init() {
	if (!sqldb) return false;

	static const char sql[] =
	    "CREATE TABLE IF NOT EXISTS renames("
	    "id INTEGER PRIMARY KEY AUTOINCREMENT,"
	    "type TEXT NOT NULL,"
	    "original TEXT NOT NULL,"
	    "alias TEXT NOT NULL,"
	    "UNIQUE(type, original));"
	    "CREATE TABLE IF NOT EXISTS measurements("
	    "id INTEGER PRIMARY KEY AUTOINCREMENT,"
	    "component TEXT NOT NULL UNIQUE,"
	    "value TEXT NOT NULL);"
	    "CREATE TABLE IF NOT EXISTS component_types("
	    "component TEXT NOT NULL PRIMARY KEY,"
	    "type INTEGER NOT NULL);"
	    "CREATE TABLE IF NOT EXISTS net_voltages("
	    "net TEXT NOT NULL PRIMARY KEY,"
	    "expected REAL,"
	    "actual REAL);"
	    "CREATE TABLE IF NOT EXISTS component_empty("
	    "component TEXT NOT NULL PRIMARY KEY);"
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
	    "CREATE TABLE IF NOT EXISTS pin_empty("
	    "pin TEXT NOT NULL PRIMARY KEY);"
	    "CREATE TABLE IF NOT EXISTS pin_deleted("
	    "pin TEXT NOT NULL PRIMARY KEY);"
	    "CREATE TABLE IF NOT EXISTS component_offsets("
	    "component TEXT NOT NULL PRIMARY KEY,"
	    "dx REAL NOT NULL,"
	    "dy REAL NOT NULL,"
	    "angle REAL NOT NULL DEFAULT 0);"
	    "CREATE TABLE IF NOT EXISTS component_sizes("
	    "component TEXT NOT NULL PRIMARY KEY,"
	    "w REAL NOT NULL, h REAL NOT NULL);"
	    "CREATE TABLE IF NOT EXISTS pin_nets("
	    "pin TEXT NOT NULL PRIMARY KEY,"
	    "net TEXT NOT NULL);"
	    "CREATE TABLE IF NOT EXISTS pin_functions("
	    "pin TEXT NOT NULL PRIMARY KEY,"
	    "function TEXT NOT NULL);"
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

	char *zErrMsg = nullptr;
	int r         = sqlite3_exec(sqldb, sql, nullptr, 0, &zErrMsg);
	if (r != SQLITE_OK) {
		SDL_LogError(SDL_LOG_CATEGORY_ERROR, "BoardState SQL error: %s", zErrMsg);
		sqlite3_free(zErrMsg);
		return false;
	}
	// Migration: add columns to existing databases (silently ignored if already present)
	sqlite3_exec(sqldb, "ALTER TABLE component_offsets ADD COLUMN angle REAL NOT NULL DEFAULT 0;", nullptr, 0, nullptr);
	sqlite3_exec(sqldb, "ALTER TABLE user_bga ADD COLUMN padding REAL NOT NULL DEFAULT 20;", nullptr, 0, nullptr);
	sqlite3_exec(sqldb, "ALTER TABLE view_state ADD COLUMN rotation INTEGER NOT NULL DEFAULT 0;", nullptr, 0, nullptr);
	sqlite3_exec(sqldb, "ALTER TABLE user_components ADD COLUMN revision TEXT NOT NULL DEFAULT '';", nullptr, 0, nullptr);
	sqlite3_exec(sqldb, "ALTER TABLE user_bga ADD COLUMN revision TEXT NOT NULL DEFAULT '';", nullptr, 0, nullptr);
	return true;
}

bool BoardState::Open(bool create) {
	std::string sqlfn = filename;
	auto pos          = sqlfn.rfind('.');
	if (pos != std::string::npos) sqlfn[pos] = '_';
	sqlfn += ".sqlite3";

	sqldb     = nullptr;
	int flags = SQLITE_OPEN_READWRITE;
	if (create) flags |= SQLITE_OPEN_CREATE;

	int r = sqlite3_open_v2(sqlfn.c_str(), &sqldb, flags, nullptr);
	if (r != SQLITE_OK) {
		SDL_LogDebug(SDL_LOG_CATEGORY_APPLICATION, "BoardState database %s could not be opened: %s", sqlfn.c_str(), sqlite3_errmsg(sqldb));
		sqldb = nullptr;
		return false;
	}
	return true;
}

bool BoardState::Load() {
	if (!Open(true)) return false;
	if (!Init()) return false;

	static const char sql[] = "SELECT type, original, alias FROM renames;";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) {
		SDL_LogError(SDL_LOG_CATEGORY_ERROR, "BoardState SELECT failed: %s", sqlite3_errmsg(sqldb));
		return false;
	}

	netRenames.clear();
	componentRenames.clear();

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
		static const char esql[] = "SELECT component FROM component_empty;";
		sqlite3_stmt *estmt;
		r = sqlite3_prepare_v2(sqldb, esql, -1, &estmt, nullptr);
		if (r == SQLITE_OK) {
			componentEmpty.clear();
			while ((r = sqlite3_step(estmt)) == SQLITE_ROW) {
				const char *comp = reinterpret_cast<const char *>(sqlite3_column_text(estmt, 0));
				if (comp) componentEmpty.insert(comp);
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
				if (revision && component && state >= kRevisionPopulated && state <= kRevisionAbsent)
					revisionComponentStates[RevisionComponentKey(revision, component)] = state;
			}
			sqlite3_finalize(rcstmt);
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
		static const char cosql[] = "SELECT component, dx, dy, angle FROM component_offsets;";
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
				componentOffsets[comp] = off;
			}
			sqlite3_finalize(costmt);
		}
	}
	{
		static const char sql[] = "SELECT component, w, h FROM component_sizes;";
		sqlite3_stmt *stmt;
		if (sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr) == SQLITE_OK) {
			componentSizes.clear();
			while (sqlite3_step(stmt) == SQLITE_ROW) {
				const char *name = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 0));
				if (name) componentSizes[name] = {(float)sqlite3_column_double(stmt, 1), (float)sqlite3_column_double(stmt, 2)};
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
		static const char vssql[] = "SELECT scale, dx, dy, rotation FROM view_state WHERE id=1;";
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

	return true;
}

bool BoardState::Close() {
	if (!sqldb) return true;
	int r = sqlite3_close(sqldb);
	sqldb = nullptr;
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

bool BoardState::RemoveRevision(const std::string &revision) {
	if (!sqldb || revision.empty()) return false;
	sqlite3_stmt *stmt;
	const char *queries[] = {
	    "DELETE FROM board_revisions WHERE revision=?;",
	    "DELETE FROM revision_component_states WHERE revision=?;"
	};
	for (const char *query : queries) {
		if (sqlite3_prepare_v2(sqldb, query, -1, &stmt, nullptr) != SQLITE_OK) return false;
		sqlite3_bind_text(stmt, 1, revision.c_str(), -1, SQLITE_TRANSIENT);
		int r = sqlite3_step(stmt);
		sqlite3_finalize(stmt);
		if (r != SQLITE_DONE) return false;
	}
	// A deleted revision no longer constrains user-added geometry; keep those
	// components as board-wide additions instead of leaving them orphaned.
	const char *unscoped[] = {
	    "UPDATE user_components SET revision='' WHERE revision=?;",
	    "UPDATE user_bga SET revision='' WHERE revision=?;"
	};
	for (const char *query : unscoped) {
		if (sqlite3_prepare_v2(sqldb, query, -1, &stmt, nullptr) != SQLITE_OK) return false;
		sqlite3_bind_text(stmt, 1, revision.c_str(), -1, SQLITE_TRANSIENT);
		int r = sqlite3_step(stmt);
		sqlite3_finalize(stmt);
		if (r != SQLITE_DONE) return false;
	}
	for (auto &uc : userComponents) if (uc.revision == revision) uc.revision.clear();
	for (auto &bga : userBGAs) if (bga.revision == revision) bga.revision.clear();
	if (activeRevision == revision) SetActiveRevision("");
	revisions.erase(std::remove(revisions.begin(), revisions.end(), revision), revisions.end());
	const std::string prefix = revision + "\x1f";
	for (auto it = revisionComponentStates.begin(); it != revisionComponentStates.end();) {
		if (it->first.compare(0, prefix.size(), prefix) == 0) it = revisionComponentStates.erase(it);
		else ++it;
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
	if (revision.empty() || component.empty() || state < kRevisionPopulated || state > kRevisionAbsent ||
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
		return true;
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

bool BoardState::SetComponentEmpty(const std::string &original) {
	if (!sqldb && !Open(true)) return false;
	if (!Init()) return false;

	static const char sql[] = "INSERT OR IGNORE INTO component_empty(component) VALUES(?);";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, original.c_str(), -1, SQLITE_TRANSIENT);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r == SQLITE_DONE) {
		componentEmpty.insert(original);
		return true;
	}
	return false;
}

bool BoardState::RemoveComponentEmpty(const std::string &original) {
	if (!sqldb) return false;
	static const char sql[] = "DELETE FROM component_empty WHERE component=?;";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, original.c_str(), -1, SQLITE_TRANSIENT);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r == SQLITE_DONE) {
		componentEmpty.erase(original);
		return true;
	}
	return false;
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

bool BoardState::SetComponentOffset(const std::string &comp_original, float dx, float dy, float angle) {
	if (!sqldb && !Open(true)) return false;
	if (!Init()) return false;
	static const char sql[] = "INSERT OR REPLACE INTO component_offsets(component, dx, dy, angle) VALUES(?, ?, ?, ?);";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, comp_original.c_str(), -1, SQLITE_TRANSIENT);
	sqlite3_bind_double(stmt, 2, dx);
	sqlite3_bind_double(stmt, 3, dy);
	sqlite3_bind_double(stmt, 4, angle);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r == SQLITE_DONE) {
		componentOffsets[comp_original] = {dx, dy, angle};
		return true;
	}
	return false;
}

bool BoardState::SetComponentSize(const std::string &comp_original, float w, float h) {
	if (!sqldb && !Open(true)) return false;
	if (!Init()) return false;
	static const char sql[] = "INSERT OR REPLACE INTO component_sizes(component, w, h) VALUES(?, ?, ?);";
	sqlite3_stmt *stmt;
	if (sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr) != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, comp_original.c_str(), -1, SQLITE_TRANSIENT);
	sqlite3_bind_double(stmt, 2, w);
	sqlite3_bind_double(stmt, 3, h);
	int r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r != SQLITE_DONE) return false;
	componentSizes[comp_original] = {w, h};
	return true;
}

bool BoardState::SetPinNet(const std::string &comp_original, const std::string &pin_original, const std::string &net_name) {
	if (!sqldb && !Open(true)) return false;
	if (!Init()) return false;
	static const char sql[] = "INSERT OR REPLACE INTO pin_nets(pin, net) VALUES(?, ?);";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;
	std::string key = comp_original + ":" + pin_original;
	sqlite3_bind_text(stmt, 1, key.c_str(), -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 2, net_name.c_str(), -1, SQLITE_TRANSIENT);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r == SQLITE_DONE) {
		pinNets[key] = net_name;
		return true;
	}
	return false;
}

bool BoardState::RemovePinNet(const std::string &comp_original, const std::string &pin_original) {
	if (!sqldb) return false;
	static const char sql[] = "DELETE FROM pin_nets WHERE pin=?;";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;
	std::string key = comp_original + ":" + pin_original;
	sqlite3_bind_text(stmt, 1, key.c_str(), -1, SQLITE_TRANSIENT);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r == SQLITE_DONE) {
		pinNets.erase(key);
		return true;
	}
	return false;
}

bool BoardState::SetViewState(float scale, float dx, float dy, int rotation) {
	if (!sqldb && !Open(true)) return false;
	if (!Init()) return false;
	static const char sql[] = "INSERT OR REPLACE INTO view_state(id, scale, dx, dy, rotation) VALUES(1, ?, ?, ?, ?);";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;
	sqlite3_bind_double(stmt, 1, scale);
	sqlite3_bind_double(stmt, 2, dx);
	sqlite3_bind_double(stmt, 3, dy);
	sqlite3_bind_int(stmt, 4, rotation);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r == SQLITE_DONE) {
		viewState = {true, scale, dx, dy, rotation};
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

bool BoardState::AddUserComponent(const UserComponent &uc) {
	if (!sqldb && !Open(true)) return false;
	if (!Init()) return false;
	static const char sql[] =
	    "INSERT OR REPLACE INTO user_components(name, x, y, w, h, side, revision) VALUES(?, ?, ?, ?, ?, ?, ?);";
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
	if (r == SQLITE_DONE) {
		auto it = std::find_if(userComponents.begin(), userComponents.end(),
		                       [&](const UserComponent &u) { return u.name == uc.name; });
		if (it != userComponents.end()) *it = uc;
		else userComponents.push_back(uc);
		return true;
	}
	return false;
}

bool BoardState::RemoveUserComponent(const std::string &name) {
	if (!sqldb) return false;
	static const char sql[] = "DELETE FROM user_components WHERE name=?;";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, name.c_str(), -1, SQLITE_TRANSIENT);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r == SQLITE_DONE) {
		userComponents.erase(
		    std::remove_if(userComponents.begin(), userComponents.end(),
		                   [&](const UserComponent &u) { return u.name == name; }),
		    userComponents.end());
		return true;
	}
	return false;
}

bool BoardState::AddUserBGA(const UserBGA &bga) {
	if (!sqldb && !Open(true)) return false;
	if (!Init()) return false;
	static const char sql[] =
	    "INSERT OR REPLACE INTO user_bga(name, x, y, rows, cols, pitch, ball_d, side, padding, revision)"
	    " VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?);";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;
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
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r == SQLITE_DONE) {
		auto it = std::find_if(userBGAs.begin(), userBGAs.end(),
		                       [&](const UserBGA &b) { return b.name == bga.name; });
		if (it != userBGAs.end()) *it = bga;
		else userBGAs.push_back(bga);
		return true;
	}
	return false;
}

bool BoardState::RemoveUserBGA(const std::string &name) {
	if (!sqldb) return false;
	static const char sql[] = "DELETE FROM user_bga WHERE name=?;";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, name.c_str(), -1, SQLITE_TRANSIENT);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r == SQLITE_DONE) {
		userBGAs.erase(
		    std::remove_if(userBGAs.begin(), userBGAs.end(),
		                   [&](const UserBGA &b) { return b.name == name; }),
		    userBGAs.end());
		return true;
	}
	return false;
}

bool BoardState::AddUserComponentPin(const UserComponentPin &p) {
	if (!sqldb && !Open(true)) return false;
	if (!Init()) return false;
	static const char sql[] =
	    "INSERT OR REPLACE INTO user_component_pins(comp, number, x, y, diameter) VALUES(?, ?, ?, ?, ?);";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, p.comp_name.c_str(), -1, SQLITE_TRANSIENT);
	sqlite3_bind_text(stmt, 2, p.number.c_str(), -1, SQLITE_TRANSIENT);
	sqlite3_bind_double(stmt, 3, p.x);
	sqlite3_bind_double(stmt, 4, p.y);
	sqlite3_bind_double(stmt, 5, p.diameter);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r == SQLITE_DONE) {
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

bool BoardState::RemoveAllUserComponentPins(const std::string &comp_name) {
	if (!sqldb) return false;
	static const char sql[] = "DELETE FROM user_component_pins WHERE comp=?;";
	sqlite3_stmt *stmt;
	int r = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, nullptr);
	if (r != SQLITE_OK) return false;
	sqlite3_bind_text(stmt, 1, comp_name.c_str(), -1, SQLITE_TRANSIENT);
	r = sqlite3_step(stmt);
	sqlite3_finalize(stmt);
	if (r == SQLITE_DONE) {
		userComponentPins.erase(
		    std::remove_if(userComponentPins.begin(), userComponentPins.end(),
		        [&](const UserComponentPin &p) { return p.comp_name == comp_name; }),
		    userComponentPins.end());
		return true;
	}
	return false;
}
