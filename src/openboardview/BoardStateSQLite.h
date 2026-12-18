#pragma once

#include <SDL.h>
#include "sqlite3.h"

#include <memory>
#include <string>

namespace BoardStateSQLite {

using Statement = std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)>;

inline Statement Prepare(sqlite3 *db, const char *sql) {
	sqlite3_stmt *stmt = nullptr;
	if (!db) return Statement(nullptr, sqlite3_finalize);
	if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) {
		SDL_LogError(SDL_LOG_CATEGORY_ERROR, "SQLite prepare failed (%s): %s", sql, sqlite3_errmsg(db));
		return Statement(nullptr, sqlite3_finalize);
	}
	return Statement(stmt, sqlite3_finalize);
}

inline bool Exec(sqlite3 *db, const char *sql) {
	if (!db) return false;
	char *err = nullptr;
	const int rc = sqlite3_exec(db, sql, nullptr, nullptr, &err);
	if (rc != SQLITE_OK) {
		SDL_LogError(SDL_LOG_CATEGORY_ERROR, "SQLite exec failed: %s", err ? err : sqlite3_errmsg(db));
		sqlite3_free(err);
		return false;
	}
	return true;
}

inline std::string ColumnText(sqlite3_stmt *stmt, int column) {
	const auto *text = reinterpret_cast<const char *>(sqlite3_column_text(stmt, column));
	if (!text) return {};
	const int bytes = sqlite3_column_bytes(stmt, column);
	return bytes > 0 ? std::string(text, static_cast<size_t>(bytes)) : std::string();
}

inline bool BindText(sqlite3_stmt *stmt, int index, const std::string &value) {
	return sqlite3_bind_text(stmt, index, value.c_str(), static_cast<int>(value.size()), SQLITE_TRANSIENT) == SQLITE_OK;
}

inline bool BindText(sqlite3_stmt *stmt, int index, const char *value) {
	const char *s = value ? value : "";
	return sqlite3_bind_text(stmt, index, s, -1, SQLITE_TRANSIENT) == SQLITE_OK;
}

inline bool BeginSavepoint(sqlite3 *db, const char *name) {
	return Exec(db, (std::string("SAVEPOINT ") + name + ";").c_str());
}

inline bool FinishSavepoint(sqlite3 *db, const char *name, bool ok) {
	if (!db) return false;
	if (ok && Exec(db, (std::string("RELEASE ") + name + ";").c_str())) return true;
	const std::string rollback = std::string("ROLLBACK TO ") + name + "; RELEASE " + name + ";";
	sqlite3_exec(db, rollback.c_str(), nullptr, nullptr, nullptr);
	return false;
}

} // namespace BoardStateSQLite
