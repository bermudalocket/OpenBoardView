#include <cmath>
#include <iostream>
#include <climits>
#include <memory>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "annotations.h"

int Annotations::SetFilename(const std::string &f) {
	filename = f;
	return 0;
}

int Annotations::Init(void) {

	char *zErrMsg = 0;
	int rc;
	char sql_table_create[] =
	    "CREATE TABLE IF NOT EXISTS annotations("
	    "ID INTEGER PRIMARY KEY AUTOINCREMENT,"
	    "VISIBLE INTEGER,"
	    "PIN TEXT,"
	    "PART TEXT,"
	    "NET TEXT,"
	    "POSX INTEGER,"
	    "POSY INTEGER,"
	    "SIDE INTEGER,"
	    "NOTE TEXT );";

	if (!sqldb) return 1;

	rc = sqlite3_exec(sqldb, sql_table_create, NULL, 0, &zErrMsg);
	if (rc != SQLITE_OK) {
		if (debug) fprintf(stderr, "SQL error: %s\n", zErrMsg);
		sqlite3_free(zErrMsg);
	}

	// Migrate: add label position and alignment columns (errors silently discarded if already present)
	sqlite3_exec(sqldb, "ALTER TABLE annotations ADD COLUMN LABELX REAL DEFAULT 0;",  NULL, 0, NULL);
	sqlite3_exec(sqldb, "ALTER TABLE annotations ADD COLUMN LABELY REAL DEFAULT 0;",  NULL, 0, NULL);
	sqlite3_exec(sqldb, "ALTER TABLE annotations ADD COLUMN ALIGN  INTEGER DEFAULT 1;", NULL, 0, NULL);

	return 0;
}

int Annotations::Load(void) {
	std::string sqlfn                        = filename;
	auto pos                                 = sqlfn.rfind('.');
	if (pos != std::string::npos) sqlfn[pos] = '_';
	sqlfn += ".sqlite3";

	sqldb = nullptr;
	int r = sqlite3_open(sqlfn.c_str(), &sqldb);
	if (r) {
		fprintf(stderr, "Can't open database: %s\n", sqlite3_errmsg(sqldb));
	} else {
		if (debug) fprintf(stderr, "Opened database successfully\n");
		Init();
		GenerateList();
	}
	return 0;
}

int Annotations::Close(void) {
	if (sqldb) {
		sqlite3_close(sqldb);
		sqldb = NULL;
	}
	return 0;
}

void Annotations::GenerateList(void) {
	sqlite3_stmt *stmt;
	const char sql[] =
	    "SELECT id,side,posx,posy,net,part,pin,note,labelx,labely,align"
	    " FROM annotations WHERE visible=1;";
	int rc;

	rc = sqlite3_prepare_v2(sqldb, sql, -1, &stmt, NULL);
	if (rc != SQLITE_OK) {
		if (debug) std::cerr << "SELECT failed: " << sqlite3_errmsg(sqldb) << std::endl;
		return;
	}

	annotations.clear();
	while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
		Annotation ann;
		ann.id      = sqlite3_column_int(stmt, 0);
		ann.side    = sqlite3_column_int(stmt, 1);
		ann.x       = sqlite3_column_double(stmt, 2);
		ann.y       = sqlite3_column_double(stmt, 3);
		ann.hovered = false;

		const char *p = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 4));
		ann.net       = p ? p : "";
		p             = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 5));
		ann.part      = p ? p : "";
		p             = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 6));
		ann.pin       = p ? p : "";
		p             = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 7));
		ann.note      = p ? p : "";

		ann.lx    = sqlite3_column_double(stmt, 8);
		ann.ly    = sqlite3_column_double(stmt, 9);
		ann.align = sqlite3_column_int(stmt, 10);

		// Freshly migrated rows: default label position to pin position
		// (user can drag it away; position is saved on next drag)
		if (ann.lx == 0.0 && ann.ly == 0.0) {
			ann.lx = ann.x;
			ann.ly = ann.y;
		}

		annotations.push_back(ann);
	}
	sqlite3_finalize(stmt);
}

void Annotations::Add(int side, double x, double y, double lx, double ly, int align,
                      const char *net, const char *part, const char *pin, const char *note) {
	char sql[10240];
	char *zErrMsg = 0;
	int r;

	sqlite3_snprintf(sizeof(sql), sql,
	                 "INSERT INTO annotations"
	                 " (visible,side,posx,posy,net,part,pin,note,labelx,labely,align)"
	                 " VALUES (1,%d,%0.0f,%0.0f,'%s','%s','%s','%q',%f,%f,%d);",
	                 side, x, y, net, part, pin, note, lx, ly, align);

	r = sqlite3_exec(sqldb, sql, NULL, 0, &zErrMsg);
	if (r != SQLITE_OK) {
		if (debug) fprintf(stderr, "SQL error: %s\n", zErrMsg);
		sqlite3_free(zErrMsg);
	}
}

void Annotations::Remove(int id) {
	char sql[1024];
	char *zErrMsg = 0;
	sqlite3_snprintf(sizeof(sql), sql, "UPDATE annotations SET visible=0 WHERE id=%d;", id);
	int r = sqlite3_exec(sqldb, sql, NULL, 0, &zErrMsg);
	if (r != SQLITE_OK) {
		if (debug) fprintf(stderr, "SQL error: %s\n", zErrMsg);
		sqlite3_free(zErrMsg);
	}
}

void Annotations::Update(int id, char *note) {
	char sql[10240];
	char *zErrMsg = 0;
	sqlite3_snprintf(sizeof(sql), sql, "UPDATE annotations SET note='%q' WHERE id=%d;", note, id);
	int r = sqlite3_exec(sqldb, sql, NULL, 0, &zErrMsg);
	if (r != SQLITE_OK) {
		if (debug) fprintf(stderr, "SQL error: %s\n", zErrMsg);
		sqlite3_free(zErrMsg);
	}
}

void Annotations::UpdatePosition(int id, double lx, double ly) {
	char sql[256];
	char *zErrMsg = 0;
	sqlite3_snprintf(sizeof(sql), sql,
	                 "UPDATE annotations SET labelx=%f,labely=%f WHERE id=%d;", lx, ly, id);
	int r = sqlite3_exec(sqldb, sql, NULL, 0, &zErrMsg);
	if (r != SQLITE_OK) {
		if (debug) fprintf(stderr, "SQL error: %s\n", zErrMsg);
		sqlite3_free(zErrMsg);
	}
}

void Annotations::UpdateAlign(int id, int align) {
	char sql[128];
	char *zErrMsg = 0;
	sqlite3_snprintf(sizeof(sql), sql,
	                 "UPDATE annotations SET align=%d WHERE id=%d;", align, id);
	int r = sqlite3_exec(sqldb, sql, NULL, 0, &zErrMsg);
	if (r != SQLITE_OK) {
		if (debug) fprintf(stderr, "SQL error: %s\n", zErrMsg);
		sqlite3_free(zErrMsg);
	}
}
