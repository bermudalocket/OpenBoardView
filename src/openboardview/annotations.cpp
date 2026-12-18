#include "platform.h" // Should be kept first
#include "annotations.h"
#include "BoardState.h"
#include "BoardStateSQLite.h"

#include <SDL.h>
#include <cmath>

namespace {
using BoardStateSQLite::BindText;
using BoardStateSQLite::ColumnText;
using BoardStateSQLite::Prepare;

bool TableExists(sqlite3 *db, const char *table) {
	auto stmt = Prepare(db, "SELECT 1 FROM sqlite_master WHERE type='table' AND name=?1;");
	if (!stmt || !BindText(stmt.get(), 1, table)) return false;
	return sqlite3_step(stmt.get()) == SQLITE_ROW;
}
} // namespace

void Annotations::Bind(BoardState *state) {
	boardState = state;
}

int Annotations::Load(void) {
	annotations.clear();
	GenerateList();
	return 0;
}

int Annotations::Close(void) {
	annotations.clear();
	boardState = nullptr;
	return 0;
}

void Annotations::GenerateList(void) {
	annotations.clear();
	if (!boardState) return;
	sqlite3 *db = boardState->Database();
	if (!db || !TableExists(db, "annotations")) return;

	auto stmt = Prepare(db,
	    "SELECT id, side, posx, posy, net, part, pin, note, labelx, labely, align"
	    " FROM annotations WHERE visible=1;");
	if (!stmt) return;

	int rc;
	while ((rc = sqlite3_step(stmt.get())) == SQLITE_ROW) {
		auto *row = stmt.get();
		Annotation ann;
		ann.id      = sqlite3_column_int(row, 0);
		ann.side    = sqlite3_column_int(row, 1);
		ann.x       = sqlite3_column_double(row, 2);
		ann.y       = sqlite3_column_double(row, 3);
		ann.hovered = false;

		ann.net  = ColumnText(row, 4);
		ann.part = ColumnText(row, 5);
		ann.pin  = ColumnText(row, 6);
		ann.note = ColumnText(row, 7);

		const bool nullLabel = sqlite3_column_type(row, 8) == SQLITE_NULL || sqlite3_column_type(row, 9) == SQLITE_NULL;
		ann.lx    = nullLabel ? ann.x : sqlite3_column_double(row, 8);
		ann.ly    = nullLabel ? ann.y : sqlite3_column_double(row, 9);
		ann.align = sqlite3_column_int(row, 10);

		// Legacy rows migrated from older schemas have default (0, 0) label coords.
		if (!nullLabel && ann.lx == 0.0 && ann.ly == 0.0 && (ann.x != 0.0 || ann.y != 0.0)) {
			ann.lx = ann.x;
			ann.ly = ann.y;
		}

		annotations.push_back(std::move(ann));
	}
	if (rc != SQLITE_DONE) {
		SDL_LogError(SDL_LOG_CATEGORY_ERROR, "Annotations SELECT failed: %s", sqlite3_errmsg(db));
	}
}

void Annotations::Add(int side, double x, double y, double lx, double ly, int align,
                      const char *net, const char *part, const char *pin, const char *note) {
	if (!boardState) return;
	sqlite3 *db = boardState->EnsureDatabase(true);
	if (!db) return;

	auto stmt = Prepare(db,
	    "INSERT INTO annotations"
	    " (visible, side, posx, posy, net, part, pin, note, labelx, labely, align)"
	    " VALUES (1, ?1, ?2, ?3, ?4, ?5, ?6, ?7, ?8, ?9, ?10);");
	if (!stmt) return;

	const bool ok =
	    sqlite3_bind_int(stmt.get(), 1, side) == SQLITE_OK &&
	    sqlite3_bind_double(stmt.get(), 2, std::isfinite(x) ? x : 0.0) == SQLITE_OK &&
	    sqlite3_bind_double(stmt.get(), 3, std::isfinite(y) ? y : 0.0) == SQLITE_OK &&
	    BindText(stmt.get(), 4, net) &&
	    BindText(stmt.get(), 5, part) &&
	    BindText(stmt.get(), 6, pin) &&
	    BindText(stmt.get(), 7, note) &&
	    sqlite3_bind_double(stmt.get(), 8, std::isfinite(lx) ? lx : 0.0) == SQLITE_OK &&
	    sqlite3_bind_double(stmt.get(), 9, std::isfinite(ly) ? ly : 0.0) == SQLITE_OK &&
	    sqlite3_bind_int(stmt.get(), 10, align) == SQLITE_OK &&
	    sqlite3_step(stmt.get()) == SQLITE_DONE;
	if (!ok) {
		SDL_LogError(SDL_LOG_CATEGORY_ERROR, "Annotations INSERT failed: %s", sqlite3_errmsg(db));
	}
}

void Annotations::Remove(int id) {
	if (!boardState || boardState->IsReadOnly()) return;
	sqlite3 *db = boardState->Database();
	if (!db) return;

	auto stmt = Prepare(db, "UPDATE annotations SET visible=0 WHERE id=?1;");
	if (!stmt) return;
	if (sqlite3_bind_int(stmt.get(), 1, id) != SQLITE_OK || sqlite3_step(stmt.get()) != SQLITE_DONE) {
		SDL_LogError(SDL_LOG_CATEGORY_ERROR, "Annotations REMOVE failed: %s", sqlite3_errmsg(db));
	}
}

void Annotations::Update(int id, const char *note) {
	if (!boardState || boardState->IsReadOnly()) return;
	sqlite3 *db = boardState->Database();
	if (!db) return;

	auto stmt = Prepare(db, "UPDATE annotations SET note=?1 WHERE id=?2;");
	if (!stmt) return;
	if (!BindText(stmt.get(), 1, note) || sqlite3_bind_int(stmt.get(), 2, id) != SQLITE_OK ||
	    sqlite3_step(stmt.get()) != SQLITE_DONE) {
		SDL_LogError(SDL_LOG_CATEGORY_ERROR, "Annotations UPDATE failed: %s", sqlite3_errmsg(db));
	}
}

void Annotations::UpdatePosition(int id, double lx, double ly) {
	if (!boardState || boardState->IsReadOnly()) return;
	sqlite3 *db = boardState->Database();
	if (!db) return;

	auto stmt = Prepare(db, "UPDATE annotations SET labelx=?1, labely=?2 WHERE id=?3;");
	if (!stmt) return;
	const bool ok =
	    sqlite3_bind_double(stmt.get(), 1, std::isfinite(lx) ? lx : 0.0) == SQLITE_OK &&
	    sqlite3_bind_double(stmt.get(), 2, std::isfinite(ly) ? ly : 0.0) == SQLITE_OK &&
	    sqlite3_bind_int(stmt.get(), 3, id) == SQLITE_OK &&
	    sqlite3_step(stmt.get()) == SQLITE_DONE;
	if (!ok) {
		SDL_LogError(SDL_LOG_CATEGORY_ERROR, "Annotations UPDATE position failed: %s", sqlite3_errmsg(db));
	}
}

void Annotations::UpdateAlign(int id, int align) {
	if (!boardState || boardState->IsReadOnly()) return;
	sqlite3 *db = boardState->Database();
	if (!db) return;

	auto stmt = Prepare(db, "UPDATE annotations SET align=?1 WHERE id=?2;");
	if (!stmt) return;
	if (sqlite3_bind_int(stmt.get(), 1, align) != SQLITE_OK ||
	    sqlite3_bind_int(stmt.get(), 2, id) != SQLITE_OK ||
	    sqlite3_step(stmt.get()) != SQLITE_DONE) {
		SDL_LogError(SDL_LOG_CATEGORY_ERROR, "Annotations UPDATE align failed: %s", sqlite3_errmsg(db));
	}
}
