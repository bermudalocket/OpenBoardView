#include "platform.h" // Should be kept first
#include "BoardState.h"
#include "BoardStateSQLite.h"

#include <cmath>
#include <functional>
#include <memory>

namespace {
using BoardStateSQLite::BindText;
using BoardStateSQLite::ColumnText;
using BoardStateSQLite::Prepare;

bool FinishWrite(sqlite3 *db, bool saved) {
	return BoardStateSQLite::FinishSavepoint(db, "bom_write", saved);
}

template <typename Map, typename Key>
typename Map::mapped_type Entry(const Map &values, const Key &key) {
	const auto value = values.find(key);
	return value == values.end() ? typename Map::mapped_type{} : value->second;
}

template <typename Map, typename Key>
void SaveEntry(std::vector<std::function<void()>> &restore, Map &values, const Key &key) {
	const auto found = values.find(key);
	if (found == values.end()) {
		restore.emplace_back([&values, key]() { values.erase(key); });
	} else {
		const auto value = found->second;
		restore.emplace_back([&values, key, value]() { values[key] = value; });
	}
}
}

bool BoardState::InitBOM() {
	static const char sql[] =
	    "CREATE TABLE IF NOT EXISTS bom_parts("
	    "id INTEGER PRIMARY KEY, reference TEXT NOT NULL, type INTEGER NOT NULL,"
	    "manufacturer TEXT NOT NULL, part_number TEXT NOT NULL, value TEXT NOT NULL,"
	    "tolerance TEXT NOT NULL, max_voltage REAL NOT NULL, dielectric TEXT NOT NULL,"
	    "package TEXT NOT NULL, ic_name TEXT NOT NULL, top_mark TEXT NOT NULL,"
	    "transistor_subtype TEXT NOT NULL, transistor_r1 TEXT NOT NULL, transistor_r2 TEXT NOT NULL,"
	    "datasheet TEXT NOT NULL);"
	    "CREATE TABLE IF NOT EXISTS bom_part_pins("
	    "part INTEGER NOT NULL REFERENCES bom_parts(id) ON DELETE CASCADE, number TEXT NOT NULL,"
	    "function TEXT NOT NULL, description TEXT NOT NULL, max_voltage REAL NOT NULL,"
	    "PRIMARY KEY(part, number));";
	return sqlite3_exec(sqldb, sql, nullptr, nullptr, nullptr) == SQLITE_OK;
}

bool BoardState::LoadBOM() {
	auto parts = Prepare(sqldb,
	    "SELECT id, reference, type, manufacturer, part_number, value, tolerance, max_voltage, dielectric, package,"
	    "ic_name, top_mark, transistor_subtype, transistor_r1, transistor_r2, datasheet FROM bom_parts ORDER BY id;");
	if (!parts) return false;
	std::vector<BOMPart> loaded;
	int result;
	while ((result = sqlite3_step(parts.get())) == SQLITE_ROW) {
		BOMPart part;
		auto &metadata = part.metadata;
		auto *row = parts.get();
		part.id = sqlite3_column_int64(row, 0);
		part.reference = ColumnText(row, 1);
		const int type = sqlite3_column_int(row, 2);
		if (type >= kComponentTypeUnknown && type < kComponentTypeCount) part.type = static_cast<EComponentType>(type);
		metadata.source = {ColumnText(row, 3), ColumnText(row, 4)};
		metadata.value = ColumnText(row, 5);
		metadata.tolerance = ColumnText(row, 6);
		const double maxV = sqlite3_column_double(row, 7);
		metadata.maxVoltage = (std::isfinite(maxV) && maxV > 0.0) ? maxV : 0.0;
		metadata.dielectric = ColumnText(row, 8);
		metadata.package = ColumnText(row, 9);
		metadata.identification = {ColumnText(row, 10), ColumnText(row, 11)};
		metadata.transistor = {ColumnText(row, 12), ColumnText(row, 13), ColumnText(row, 14)};
		metadata.datasheet = ColumnText(row, 15);
		loaded.push_back(std::move(part));
	}
	if (result != SQLITE_DONE) return false;

	auto pins = Prepare(sqldb, "SELECT part, number, function, description, max_voltage FROM bom_part_pins ORDER BY part, number;");
	if (!pins) return false;
	auto part = loaded.begin();
	while ((result = sqlite3_step(pins.get())) == SQLITE_ROW) {
		auto *row = pins.get();
		const auto id = sqlite3_column_int64(row, 0);
		while (part != loaded.end() && part->id < id) ++part;
		if (part == loaded.end() || part->id != id) continue;
		auto &pin = part->pins[ColumnText(row, 1)];
		pin.function = ColumnText(row, 2);
		pin.description = ColumnText(row, 3);
		const double pinMaxV = sqlite3_column_double(row, 4);
		pin.maxVoltage = (std::isfinite(pinMaxV) && pinMaxV > 0.0) ? pinMaxV : 0.0;
	}
	if (result != SQLITE_DONE) return false;
	bomParts = std::move(loaded);
	return true;
}

bool BoardState::SaveBOMPart(BOMPart part) {
	if (!EnsureDatabase(true)) return false;
	if (!BoardStateSQLite::BeginSavepoint(sqldb, "bom_write")) return false;

	const auto &data = part.metadata;
	auto stmt = Prepare(sqldb,
	    "INSERT INTO bom_parts(id, type, max_voltage, reference, manufacturer, part_number, value, tolerance, dielectric,"
	    "package, ic_name, top_mark, transistor_subtype, transistor_r1, transistor_r2, datasheet)"
	    "VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);");
	const int bindId = part.id > 0 ? sqlite3_bind_int64(stmt.get(), 1, part.id) : sqlite3_bind_null(stmt.get(), 1);
	bool saved = stmt && bindId == SQLITE_OK &&
	             sqlite3_bind_int(stmt.get(), 2, part.type) == SQLITE_OK &&
	             sqlite3_bind_double(stmt.get(), 3, data.maxVoltage) == SQLITE_OK;
	const std::string *fields[] = {
	    &part.reference, &data.source.manufacturer, &data.source.partNumber, &data.value, &data.tolerance,
	    &data.dielectric, &data.package, &data.identification.name, &data.identification.topMark,
	    &data.transistor.subtype, &data.transistor.r1, &data.transistor.r2, &data.datasheet,
	};
	int index = 4;
	for (const auto *field : fields) saved = saved && BindText(stmt.get(), index++, *field);
	saved = saved && sqlite3_step(stmt.get()) == SQLITE_DONE;
	stmt.reset();
	if (!saved) return FinishWrite(sqldb, false);

	if (part.id <= 0) part.id = sqlite3_last_insert_rowid(sqldb);
	if (!part.pins.empty()) {
		stmt = Prepare(sqldb, "INSERT INTO bom_part_pins(part, number, function, description, max_voltage) VALUES(?, ?, ?, ?, ?);");
		for (const auto &entry : part.pins) {
			const auto &pin = entry.second;
			saved = stmt && sqlite3_bind_int64(stmt.get(), 1, part.id) == SQLITE_OK &&
			        BindText(stmt.get(), 2, entry.first) && BindText(stmt.get(), 3, pin.function) &&
			        BindText(stmt.get(), 4, pin.description) && sqlite3_bind_double(stmt.get(), 5, pin.maxVoltage) == SQLITE_OK &&
			        sqlite3_step(stmt.get()) == SQLITE_DONE;
			if (!saved) break;
			sqlite3_reset(stmt.get());
		}
		stmt.reset();
	}
	if (!FinishWrite(sqldb, saved)) return false;
	bomParts.push_back(std::move(part));
	std::sort(bomParts.begin(), bomParts.end(), [](const BOMPart &a, const BOMPart &b) { return a.id < b.id; });
	return true;
}

bool BoardState::DeleteBOMPart(long long id) {
	if (id <= 0 || !sqldb || readOnly) return false;
	auto stmt = Prepare(sqldb, "DELETE FROM bom_parts WHERE id = ?;");
	if (!stmt) return false;
	const bool ok = sqlite3_bind_int64(stmt.get(), 1, id) == SQLITE_OK &&
	                sqlite3_step(stmt.get()) == SQLITE_DONE &&
	                sqlite3_changes(sqldb) == 1;
	if (!ok) return false;
	bomParts.erase(std::remove_if(bomParts.begin(), bomParts.end(),
	    [id](const BOMPart &part) { return part.id == id; }), bomParts.end());
	return true;
}

BoardState::PartMetadata BoardState::GetPartMetadata(const std::string &original, const std::string &revision) const {
	PartMetadata data;
	data.source = Entry(componentSources, original);
	data.identification = Entry(componentICDetails, original);
	data.transistor = GetTransistorDetails(original);
	data.value = GetAssignedComponentMeasurement(original, revision);
	data.tolerance = GetComponentTolerance(original);
	data.maxVoltage = GetComponentMaxVoltage(original);
	data.dielectric = GetCapacitorDielectric(original);
	data.package = Entry(componentPackages, original);
	data.datasheet = Entry(componentDatasheets, original);
	return data;
}

BoardState::PartPinMetadata BoardState::GetPartPinMetadata(const std::string &owner, const std::string &number) const {
	PartPinMetadata pin;
	const std::string key = owner + ":" + number;
	pin.function = Entry(pinFunctions, key);
	pin.description = Entry(datasheetPinDescriptions, key);
	pin.maxVoltage = GetPinMaxVoltage(owner, number);
	return pin;
}

bool BoardState::SetPartMetadata(const std::string &original, const std::string &revision, EComponentType typeOverride,
                                 const PartMetadata &data, const PartPinEdits &pins) {
	if (original.empty() || !EnsureDatabase(true)) return false;
	if (!BoardStateSQLite::BeginSavepoint(sqldb, "bom_write")) return false;

	// The field setters update their caches immediately. Restore the affected entries if any write fails.
	std::vector<std::function<void()>> restore;
	const auto priorVersion = measurementVersion;
	if (revision.empty()) {
		SaveEntry(restore, componentMeasurements, original);
	} else {
		const auto revIt = revisionComponentMeasurements.find(revision);
		if (revIt == revisionComponentMeasurements.end()) {
			restore.emplace_back([this, revision]() { revisionComponentMeasurements.erase(revision); });
		} else {
			SaveEntry(restore, revIt->second, original);
		}
	}
	SaveEntry(restore, componentTypes, original);
	SaveEntry(restore, componentSources, original);
	SaveEntry(restore, componentICDetails, original);
	SaveEntry(restore, transistorDetails, original);
	SaveEntry(restore, componentTolerances, original);
	SaveEntry(restore, componentMaxVoltages, original);
	SaveEntry(restore, capacitorDielectrics, original);
	SaveEntry(restore, componentPackages, original);
	SaveEntry(restore, componentDatasheets, original);

	bool saved = (typeOverride == kComponentTypeCount ? RemoveComponentType(original) : SetComponentType(original, typeOverride)) &&
	             SetComponentMeasurement(original, data.value, revision) &&
	             SetComponentSource(original, data.source) &&
	             SetComponentICDetails(original, data.identification.name, data.identification.topMark) &&
	             SetTransistorDetails(original, data.transistor) &&
	             SetComponentTolerance(original, data.tolerance) &&
	             SetComponentMaxVoltage(original, data.maxVoltage) &&
	             SetCapacitorDielectric(original, data.dielectric) &&
	             SetComponentPackage(original, data.package) &&
	             SetComponentDatasheet(original, data.datasheet);
	for (const auto &entry : pins) {
		if (!saved) break;
		const auto &owner = entry.first.first;
		const auto &number = entry.first.second;
		const auto &pin = entry.second;
		const auto key = owner + ":" + number;
		SaveEntry(restore, pinFunctions, key);
		SaveEntry(restore, datasheetPinDescriptions, key);
		SaveEntry(restore, pinMaxVoltages, entry.first);
		saved = (pin.function.empty() ? RemovePinFunction(owner, number) : SetPinFunction(owner, number, pin.function)) &&
		        SetDatasheetPinDescription(owner, number, pin.description) &&
		        SetPinMaxVoltage(owner, number, pin.maxVoltage);
	}
	if (FinishWrite(sqldb, saved)) return true;
	for (auto it = restore.rbegin(); it != restore.rend(); ++it) (*it)();
	measurementVersion = priorVersion;
	return false;
}
