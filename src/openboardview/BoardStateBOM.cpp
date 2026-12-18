#include "platform.h" // Should be kept first
#include "BoardState.h"

#include "sqlite3.h"

#include <functional>
#include <memory>

namespace {
using Statement = std::unique_ptr<sqlite3_stmt, decltype(&sqlite3_finalize)>;

Statement Prepare(sqlite3 *db, const char *sql) {
	sqlite3_stmt *stmt = nullptr;
	sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr);
	return Statement(stmt, sqlite3_finalize);
}

std::string Text(sqlite3_stmt *stmt, int column) {
	const auto *text = reinterpret_cast<const char *>(sqlite3_column_text(stmt, column));
	return text ? std::string(text, sqlite3_column_bytes(stmt, column)) : std::string();
}

bool BindText(sqlite3_stmt *stmt, int index, const std::string &value) {
	return sqlite3_bind_text(stmt, index, value.c_str(), static_cast<int>(value.size()), SQLITE_TRANSIENT) == SQLITE_OK;
}

bool FinishWrite(sqlite3 *db, bool saved) {
	if (saved && sqlite3_exec(db, "RELEASE bom_write;", nullptr, nullptr, nullptr) == SQLITE_OK) return true;
	sqlite3_exec(db, "ROLLBACK TO bom_write; RELEASE bom_write;", nullptr, nullptr, nullptr);
	return false;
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
		part.reference = Text(row, 1);
		const int type = sqlite3_column_int(row, 2);
		if (type >= kComponentTypeUnknown && type < kComponentTypeCount) part.type = static_cast<EComponentType>(type);
		metadata.source = {Text(row, 3), Text(row, 4)};
		metadata.value = Text(row, 5);
		metadata.tolerance = Text(row, 6);
		metadata.maxVoltage = sqlite3_column_double(row, 7);
		metadata.dielectric = Text(row, 8);
		metadata.package = Text(row, 9);
		metadata.identification = {Text(row, 10), Text(row, 11)};
		metadata.transistor = {Text(row, 12), Text(row, 13), Text(row, 14)};
		metadata.datasheet = Text(row, 15);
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
		auto &pin = part->pins[Text(row, 1)];
		pin.function = Text(row, 2);
		pin.description = Text(row, 3);
		pin.maxVoltage = sqlite3_column_double(row, 4);
	}
	if (result != SQLITE_DONE) return false;
	bomParts = std::move(loaded);
	return true;
}

bool BoardState::SaveBOMPart(BOMPart part) {
	if ((!sqldb && !Open(true)) || !Init()) return false;
	if (sqlite3_exec(sqldb, "SAVEPOINT bom_write;", nullptr, nullptr, nullptr) != SQLITE_OK) return false;

	const auto &data = part.metadata;
	auto stmt = Prepare(sqldb,
	    "INSERT INTO bom_parts(type, max_voltage, reference, manufacturer, part_number, value, tolerance, dielectric,"
	    "package, ic_name, top_mark, transistor_subtype, transistor_r1, transistor_r2, datasheet)"
	    "VALUES(?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);");
	bool saved = stmt && sqlite3_bind_int(stmt.get(), 1, part.type) == SQLITE_OK &&
	             sqlite3_bind_double(stmt.get(), 2, data.maxVoltage) == SQLITE_OK;
	const std::string *fields[] = {
	    &part.reference, &data.source.manufacturer, &data.source.partNumber, &data.value, &data.tolerance,
	    &data.dielectric, &data.package, &data.identification.name, &data.identification.topMark,
	    &data.transistor.subtype, &data.transistor.r1, &data.transistor.r2, &data.datasheet,
	};
	int index = 3;
	for (const auto *field : fields) saved = saved && BindText(stmt.get(), index++, *field);
	saved = saved && sqlite3_step(stmt.get()) == SQLITE_DONE;
	stmt.reset();
	if (!saved) return FinishWrite(sqldb, false);

	part.id = sqlite3_last_insert_rowid(sqldb);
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
	if (original.empty() || (!sqldb && !Open(true)) || !Init()) return false;
	if (sqlite3_exec(sqldb, "SAVEPOINT bom_write;", nullptr, nullptr, nullptr) != SQLITE_OK) return false;

	// The field setters update their caches immediately. Restore the affected entries if any write fails.
	std::vector<std::function<void()>> restore;
	auto &measurements = revision.empty() ? componentMeasurements : revisionComponentMeasurements[revision];
	const auto priorVersion = measurementVersion;
	SaveEntry(restore, measurements, original);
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
