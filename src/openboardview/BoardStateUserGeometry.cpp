#include "platform.h" // Should be kept first
#include "BoardState.h"
#include "BoardStateSQLite.h"

#include "sqlite3.h"

#include <algorithm>
#include <cmath>
#include <iomanip>
#include <limits>
#include <locale>
#include <sstream>

namespace {
using BoardStateSQLite::BindText;
using BoardStateSQLite::ColumnText;
using BoardStateSQLite::Prepare;
} // namespace

bool BoardState::LoadDaughterboardOutlines() {
	daughterboardOutlines.clear();
	auto stmt = Prepare(sqldb, "SELECT id, vertices FROM daughterboard_outlines;");
	if (!stmt) return false;
	int result;
	while ((result = sqlite3_step(stmt.get())) == SQLITE_ROW) {
		const auto text = ColumnText(stmt.get(), 1);
		if (text.empty()) continue;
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
			daughterboardOutlines.emplace(sqlite3_column_int64(stmt.get(), 0), std::move(outline));
	}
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
	if (!EnsureDatabase(true)) return false;

	auto stmt = Prepare(sqldb, "INSERT OR REPLACE INTO daughterboard_outlines(id, vertices) VALUES(?, ?);");
	if (!stmt) return false;
	const auto vertices = data.str();
	const int bindId = id ? sqlite3_bind_int64(stmt.get(), 1, id) : sqlite3_bind_null(stmt.get(), 1);
	const bool saved = bindId == SQLITE_OK &&
	    BindText(stmt.get(), 2, vertices) &&
	    BoardStateSQLite::StepDone(sqldb, stmt.get());
	if (!saved) return false;
	if (!id) id = sqlite3_last_insert_rowid(sqldb);
	daughterboardOutlines[id] = outline;
	return true;
}

bool BoardState::DeleteDaughterboardOutline(int64_t id) {
	if (!sqldb || readOnly) return false;
	if (!BoardStateSQLite::ExecInt64(sqldb, "DELETE FROM daughterboard_outlines WHERE id = ?;", id)) return false;
	daughterboardOutlines.erase(id);
	return true;
}

bool BoardState::BoardOutlineBounds::IsValid() const {
	return valid && std::isfinite(minX) && std::isfinite(minY) &&
	       std::isfinite(maxX) && std::isfinite(maxY) &&
	       maxX > minX && maxY > minY;
}

bool BoardState::BoardOutlineBounds::operator==(const BoardOutlineBounds &other) const {
	if (!valid && !other.valid) return true;
	return valid == other.valid && minX == other.minX && minY == other.minY &&
	       maxX == other.maxX && maxY == other.maxY;
}

std::pair<float, float> BoardState::BoardOutlineBounds::MapPoint(float x, float y, const BoardOutlineBounds &target) const {
	if (!IsValid() || !target.IsValid()) return {x, y};
	const double sx = (double(target.maxX) - double(target.minX)) / (double(maxX) - double(minX));
	const double sy = (double(target.maxY) - double(target.minY)) / (double(maxY) - double(minY));
	return {
	    static_cast<float>(double(target.minX) + (double(x) - double(minX)) * sx),
	    static_cast<float>(double(target.minY) + (double(y) - double(minY)) * sy),
	};
}

BoardState::BoardOutlineBounds BoardState::BoardOutlineBounds::Anchored(
    const BoardOutlineBounds &current, float newWidth, float newHeight, int anchorX, int anchorY) {
	if (!current.IsValid() || !std::isfinite(newWidth) || !std::isfinite(newHeight) ||
	    newWidth <= 0.f || newHeight <= 0.f) return {};
	BoardOutlineBounds out;
	out.valid = true;
	if (anchorX < 0) {
		out.minX = current.minX;
		out.maxX = static_cast<float>(double(current.minX) + double(newWidth));
	} else if (anchorX > 0) {
		out.maxX = current.maxX;
		out.minX = static_cast<float>(double(current.maxX) - double(newWidth));
	} else {
		const double cx = (double(current.minX) + double(current.maxX)) * 0.5;
		out.minX = static_cast<float>(cx - double(newWidth) * 0.5);
		out.maxX = static_cast<float>(cx + double(newWidth) * 0.5);
	}
	if (anchorY < 0) {
		out.minY = current.minY;
		out.maxY = static_cast<float>(double(current.minY) + double(newHeight));
	} else if (anchorY > 0) {
		out.maxY = current.maxY;
		out.minY = static_cast<float>(double(current.maxY) - double(newHeight));
	} else {
		const double cy = (double(current.minY) + double(current.maxY)) * 0.5;
		out.minY = static_cast<float>(cy - double(newHeight) * 0.5);
		out.maxY = static_cast<float>(cy + double(newHeight) * 0.5);
	}
	return out.IsValid() ? out : BoardOutlineBounds{};
}

BoardState::BoardOutlineBounds BoardState::BoardOutlineBounds::EdgeAdjusted(
    const BoardOutlineBounds &current, float leftDelta, float rightDelta, float bottomDelta, float topDelta) {
	if (!current.IsValid() || !std::isfinite(leftDelta) || !std::isfinite(rightDelta) ||
	    !std::isfinite(bottomDelta) || !std::isfinite(topDelta)) return {};
	BoardOutlineBounds out;
	out.valid = true;
	out.minX = static_cast<float>(double(current.minX) - double(leftDelta));
	out.maxX = static_cast<float>(double(current.maxX) + double(rightDelta));
	out.minY = static_cast<float>(double(current.minY) - double(bottomDelta));
	out.maxY = static_cast<float>(double(current.maxY) + double(topDelta));
	return out.IsValid() ? out : BoardOutlineBounds{};
}

bool BoardState::SetBoardOutlineBounds(const BoardOutlineBounds &bounds) {
	if (!bounds.IsValid()) return false;
	if (!EnsureDatabase(true)) return false;
	auto stmt = Prepare(sqldb, "INSERT OR REPLACE INTO board_outline_bounds(id, min_x, min_y, max_x, max_y) VALUES(1, ?, ?, ?, ?);");
	const bool saved = stmt &&
	    sqlite3_bind_double(stmt.get(), 1, bounds.minX) == SQLITE_OK &&
	    sqlite3_bind_double(stmt.get(), 2, bounds.minY) == SQLITE_OK &&
	    sqlite3_bind_double(stmt.get(), 3, bounds.maxX) == SQLITE_OK &&
	    sqlite3_bind_double(stmt.get(), 4, bounds.maxY) == SQLITE_OK &&
	    BoardStateSQLite::StepDone(sqldb, stmt.get());
	if (!saved) return false;
	boardOutlineBounds = bounds;
	return true;
}

bool BoardState::ClearBoardOutlineBounds() {
	if (!sqldb) {
		boardOutlineBounds = BoardOutlineBounds{};
		return true;
	}
	if (readOnly) return false;
	if (!BoardStateSQLite::Exec(sqldb, "DELETE FROM board_outline_bounds WHERE id=1;")) return false;
	boardOutlineBounds = BoardOutlineBounds{};
	return true;
}


static bool WriteUserComponent(sqlite3 *sqldb, const BoardState::UserComponent &uc, bool replace) {
	const char *sql = replace ?
	    "INSERT OR REPLACE INTO user_components(name, x, y, w, h, side, revision) VALUES(?, ?, ?, ?, ?, ?, ?);" :
	    "INSERT INTO user_components(name, x, y, w, h, side, revision) SELECT ?, ?, ?, ?, ?, ?, ? "
	    "WHERE NOT EXISTS (SELECT 1 FROM user_bga WHERE name=?1 COLLATE NOCASE) "
	    "AND NOT EXISTS (SELECT 1 FROM user_components WHERE name=?1 COLLATE NOCASE) "
	    "AND NOT EXISTS (SELECT 1 FROM user_component_pins WHERE comp=?1 COLLATE NOCASE);";
	auto stmt = Prepare(sqldb, sql);
	const bool ok = stmt &&
	                BindText(stmt.get(), 1, uc.name) &&
	                sqlite3_bind_double(stmt.get(), 2, uc.x) == SQLITE_OK &&
	                sqlite3_bind_double(stmt.get(), 3, uc.y) == SQLITE_OK &&
	                sqlite3_bind_double(stmt.get(), 4, uc.w) == SQLITE_OK &&
	                sqlite3_bind_double(stmt.get(), 5, uc.h) == SQLITE_OK &&
	                sqlite3_bind_int(stmt.get(), 6, uc.side) == SQLITE_OK &&
	                BindText(stmt.get(), 7, uc.revision) &&
	                BoardStateSQLite::StepDone(sqldb, stmt.get());
	return ok && sqlite3_changes(sqldb) == 1;
}

bool BoardState::AddUserComponent(const UserComponent &uc) {
	if (!EnsureDatabase(true) || !WriteUserComponent(sqldb, uc, true)) return false;
	auto it = std::find_if(userComponents.begin(), userComponents.end(),
	                       [&](const UserComponent &u) { return u.name == uc.name; });
	if (it != userComponents.end()) *it = uc;
	else userComponents.push_back(uc);
	return true;
}

static bool ExecuteNamedStatement(sqlite3 *sqldb, const char *sql, const std::string &name) {
	return BoardStateSQLite::ExecText1(sqldb, sql, name);
}

bool BoardState::SetComponentDeleted(const std::string &original, bool deleted) {
	if (!deleted && !sqldb) { deletedComponents.erase(original); return true; }
	if (!deleted ? readOnly : !EnsureDatabase(true)) return false;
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

bool BoardState::ReplaceUserComponentPins(const std::string &comp_name, const std::vector<UserComponentPin> &pads) {
	if (pads.empty() && !sqldb) {
		if (readOnly) return false;
		userComponentPins.erase(std::remove_if(userComponentPins.begin(), userComponentPins.end(),
		    [&](const UserComponentPin &pad) { return pad.comp_name == comp_name; }), userComponentPins.end());
		return true;
	}
	if (!EnsureDatabase(true)) return false;
	if (!BoardStateSQLite::BeginSavepoint(sqldb, "user_pins_replace")) return false;
	const bool saved = ExecuteNamedStatement(sqldb, kDeleteUserPads, comp_name) &&
	                   InsertUserPads(sqldb, comp_name, pads);
	if (!BoardStateSQLite::FinishSavepoint(sqldb, "user_pins_replace", saved)) return false;
	userComponentPins.erase(std::remove_if(userComponentPins.begin(), userComponentPins.end(),
	    [&](const UserComponentPin &pad) { return pad.comp_name == comp_name; }), userComponentPins.end());
	userComponentPins.insert(userComponentPins.end(), pads.begin(), pads.end());
	pinAlignments.erase(comp_name);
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
	if (!EnsureDatabase(true)) return false;
	auto stmt = Prepare(sqldb, "INSERT OR REPLACE INTO user_component_pins(comp, number, x, y, diameter) VALUES(?, ?, ?, ?, ?);");
	if (!stmt || !WriteUserPad(stmt.get(), p)) return false;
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

bool BoardState::RemoveUserComponentPin(const std::string &comp_name, const std::string &number) {
	if (!sqldb || readOnly) return false;
	if (!BoardStateSQLite::ExecText2(sqldb, "DELETE FROM user_component_pins WHERE comp=? AND number=?;",
	                                 comp_name, number)) return false;
	userComponentPins.erase(
	    std::remove_if(userComponentPins.begin(), userComponentPins.end(),
	        [&](const UserComponentPin &p) { return p.comp_name == comp_name && p.number == number; }),
	    userComponentPins.end());
	return true;
}

static void EraseUserPads(std::vector<BoardState::UserComponentPin> &pads, const std::string &name) {
	pads.erase(std::remove_if(pads.begin(), pads.end(),
	    [&](const BoardState::UserComponentPin &pad) { return pad.comp_name == name; }), pads.end());
}

bool BoardState::RemoveAllUserComponentPins(const std::string &comp_name) {
	if (!sqldb || readOnly) return false;
	if (!ExecuteNamedStatement(sqldb, kDeleteUserPads, comp_name)) return false;
	EraseUserPads(userComponentPins, comp_name);
	return true;
}

bool BoardState::RemoveUserComponentWithPins(const std::string &name, bool bga) {
	if (!sqldb || readOnly || !BoardStateSQLite::BeginSavepoint(sqldb, "user_footprint")) return false;
	const bool ok = ExecuteNamedStatement(sqldb, bga ? "DELETE FROM user_bga WHERE name=?;" : kDeleteUserComponent, name) &&
	                sqlite3_changes(sqldb) == 1 &&
	                ExecuteNamedStatement(sqldb, kDeleteUserPads, name);
	if (!BoardStateSQLite::FinishSavepoint(sqldb, "user_footprint", ok)) return false;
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
	if (!EnsureDatabase(true)) return false;
	auto stmt = Prepare(sqldb, "INSERT OR REPLACE INTO reference_shapes(id,x,y,width,height,side,ellipse) VALUES(?,?,?,?,?,?,?);");
	const bool ok = stmt &&
	    (id ? sqlite3_bind_int64(stmt.get(), 1, id) : sqlite3_bind_null(stmt.get(), 1)) == SQLITE_OK &&
	    sqlite3_bind_double(stmt.get(), 2, shape.x) == SQLITE_OK &&
	    sqlite3_bind_double(stmt.get(), 3, shape.y) == SQLITE_OK &&
	    sqlite3_bind_double(stmt.get(), 4, shape.width) == SQLITE_OK &&
	    sqlite3_bind_double(stmt.get(), 5, shape.height) == SQLITE_OK &&
	    sqlite3_bind_int(stmt.get(), 6, shape.side) == SQLITE_OK &&
	    sqlite3_bind_int(stmt.get(), 7, shape.ellipse ? 1 : 0) == SQLITE_OK &&
	    BoardStateSQLite::StepDone(sqldb, stmt.get());
	if (!ok) return false;
	if (!id) id = sqlite3_last_insert_rowid(sqldb);
	referenceShapes[id] = shape;
	return true;
}

bool BoardState::DeleteReferenceShape(int64_t id) {
	if (!sqldb || readOnly) return false;
	if (!BoardStateSQLite::ExecInt64(sqldb, "DELETE FROM reference_shapes WHERE id=?;", id)) return false;
	referenceShapes.erase(id);
	return true;
}
