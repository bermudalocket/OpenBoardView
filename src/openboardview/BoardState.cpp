#include "platform.h" // Should be kept first
#include "BoardState.h"
#include "BoardStateSQLite.h"

#include "sqlite3.h"

#include <algorithm>
#include <cmath>

namespace {
using BoardStateSQLite::BindText;
using BoardStateSQLite::ColumnText;
using BoardStateSQLite::Prepare;
} // namespace

std::string BoardState::RevisionComponentKey(const std::string &revision, const std::string &component) {
	return revision + "\x1f" + component;
}

bool BoardState::AddRevision(const std::string &revision) {
	if (revision.empty() || !EnsureDatabase(true)) return false;
	if (!BoardStateSQLite::ExecText1(sqldb, "INSERT OR IGNORE INTO board_revisions(revision) VALUES(?);", revision))
		return false;
	if (std::find(revisions.begin(), revisions.end(), revision) == revisions.end()) revisions.push_back(revision);
	std::sort(revisions.begin(), revisions.end());
	return true;
}

bool BoardState::RemoveRevision(std::string revision) {
	if (!sqldb || readOnly || revision.empty()) return false;
	if (!BoardStateSQLite::BeginSavepoint(sqldb, "remove_revision")) return false;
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
	bool ok = true;
	for (const char *query : queries) {
		if (!BoardStateSQLite::ExecText1(sqldb, query, revision)) { ok = false; break; }
	}
	if (!BoardStateSQLite::FinishSavepoint(sqldb, "remove_revision", ok)) return false;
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
	if (original.empty() || !EnsureDatabase(true)) return false;
	for (const auto &change : changes) {
		if (std::find(revisions.begin(), revisions.end(), change.first) == revisions.end()) return false;
	}
	if (!BoardStateSQLite::BeginSavepoint(sqldb, "component_visibility")) return false;
	bool ok = true;
	for (const auto &change : changes) {
		const char *sql = change.second ? "INSERT OR IGNORE INTO revision_hidden_components(revision, component) VALUES(?, ?);"
		                                : "DELETE FROM revision_hidden_components WHERE revision=? AND component=?;";
		if (!BoardStateSQLite::ExecText2(sqldb, sql, change.first, original)) { ok = false; break; }
	}
	if (!BoardStateSQLite::FinishSavepoint(sqldb, "component_visibility", ok)) return false;
	for (const auto &change : changes) {
		if (change.second) hiddenComponentsByRevision[change.first].insert(original);
		else hiddenComponentsByRevision[change.first].erase(original);
	}
	return true;
}

bool BoardState::SetActiveRevision(const std::string &revision) {
	if ((!revision.empty() && std::find(revisions.begin(), revisions.end(), revision) == revisions.end()) ||
	    !EnsureDatabase(true)) return false;
	if (revision.empty()) {
		if (!BoardStateSQLite::Exec(sqldb, "DELETE FROM active_revision WHERE id=1;")) return false;
	} else {
		if (!BoardStateSQLite::ExecText1(sqldb, "INSERT OR REPLACE INTO active_revision(id, revision) VALUES(1, ?);", revision))
			return false;
	}
	activeRevision = revision;
	return true;
}

bool BoardState::SetRevisionComponentState(const std::string &revision, const std::string &component, int state) {
	if (revision.empty() || component.empty() || state < kRevisionPopulated || state > COPPER_BYPASSED ||
	    std::find(revisions.begin(), revisions.end(), revision) == revisions.end() ||
	    !EnsureDatabase(true)) return false;
	auto stmt = Prepare(sqldb, "INSERT OR REPLACE INTO revision_component_states(revision, component, state) VALUES(?, ?, ?);");
	const bool ok = stmt && BindText(stmt.get(), 1, revision) && BindText(stmt.get(), 2, component) &&
	                sqlite3_bind_int(stmt.get(), 3, state) == SQLITE_OK &&
	                BoardStateSQLite::StepDone(sqldb, stmt.get());
	if (!ok) return false;
	revisionComponentStates[RevisionComponentKey(revision, component)] = state;
	return true;
}

bool BoardState::RemoveRevisionComponentState(const std::string &revision, const std::string &component) {
	if (!sqldb) {
		revisionComponentStates.erase(RevisionComponentKey(revision, component));
		return true;
	}
	if (readOnly) return false;
	if (!BoardStateSQLite::ExecText2(sqldb, "DELETE FROM revision_component_states WHERE revision=? AND component=?;",
	                                 revision, component)) return false;
	revisionComponentStates.erase(RevisionComponentKey(revision, component));
	return true;
}

int BoardState::GetRevisionComponentState(const std::string &revision, const std::string &component) const {
	auto it = revisionComponentStates.find(RevisionComponentKey(revision, component));
	return it == revisionComponentStates.end() ? kRevisionDefault : it->second;
}

bool BoardState::SaveNetRename(const std::string &original, const std::string &alias, const NetMergeChanges &merges) {
	if (!EnsureDatabase(true)) return false;
	if (!BoardStateSQLite::BeginSavepoint(sqldb, "net_rename")) return false;
	auto found = netRenames.find(original);
	const std::string previous = found == netRenames.end() ? "" : found->second;
	bool saved = alias.empty() ? RemoveNetRename(original) : SetNetRename(original, alias);
	for (const auto &merge : merges) {
		if (!saved) break;
		saved = merge.second.empty()
		    ? BoardStateSQLite::ExecText1(sqldb, "DELETE FROM net_merge_survivors WHERE absorbed=?;", merge.first)
		    : BoardStateSQLite::ExecText2(sqldb, "INSERT OR REPLACE INTO net_merge_survivors(absorbed, survivor) VALUES(?, ?);",
		                                  merge.first, merge.second);
	}
	if (!BoardStateSQLite::FinishSavepoint(sqldb, "net_rename", saved)) {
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
	if (!EnsureDatabase(true)) return false;
	if (!BoardStateSQLite::ExecText2(sqldb, "INSERT OR REPLACE INTO renames(type, original, alias) VALUES('net', ?, ?);",
	                                 original, alias)) return false;
	netRenames[original] = alias;
	return true;
}

bool BoardState::SetComponentRename(const std::string &original, const std::string &alias) {
	if (!EnsureDatabase(true)) return false;
	if (!BoardStateSQLite::ExecText2(sqldb, "INSERT OR REPLACE INTO renames(type, original, alias) VALUES('component', ?, ?);",
	                                 original, alias)) return false;
	componentRenames[original] = alias;
	return true;
}

bool BoardState::RemoveNetRename(const std::string &original) {
	if (!sqldb) { netRenames.erase(original); return true; }
	if (readOnly) return false;
	if (!BoardStateSQLite::ExecText1(sqldb, "DELETE FROM renames WHERE type='net' AND original=?;", original)) return false;
	netRenames.erase(original);
	return true;
}

bool BoardState::RemoveComponentRename(const std::string &original) {
	if (!sqldb) { componentRenames.erase(original); return true; }
	if (readOnly) return false;
	if (!BoardStateSQLite::ExecText1(sqldb, "DELETE FROM renames WHERE type='component' AND original=?;", original)) return false;
	componentRenames.erase(original);
	return true;
}

bool BoardState::SetComponentMeasurement(const std::string &original, const std::string &value) {
	if (value.empty()) return RemoveComponentMeasurement(original);
	if (!EnsureDatabase(true)) return false;
	if (!BoardStateSQLite::ExecText2(sqldb, "INSERT OR REPLACE INTO measurements(component, value) VALUES(?, ?);",
	                                 original, value)) return false;
	componentMeasurements[original] = value;
	++measurementVersion;
	return true;
}

bool BoardState::RemoveComponentMeasurement(const std::string &original) {
	if (!sqldb) {
		if (componentMeasurements.erase(original)) ++measurementVersion;
		return true;
	}
	if (readOnly) return false;
	if (!BoardStateSQLite::ExecText1(sqldb, "DELETE FROM measurements WHERE component=?;", original)) return false;
	componentMeasurements.erase(original);
	++measurementVersion;
	return true;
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
	const bool clear = details.subtype.empty();
	if (clear && !sqldb) { transistorDetails.erase(original); return true; }
	if (clear ? readOnly : !EnsureDatabase(true)) return false;
	const bool hasBiasResistors = details.IsPreBiasedBJT();
	bool ok = false;
	if (clear) {
		ok = BoardStateSQLite::ExecText1(sqldb, "DELETE FROM transistor_subtypes WHERE component=?;", original);
	} else {
		auto stmt = Prepare(sqldb, "INSERT OR REPLACE INTO transistor_subtypes(component, subtype, r1, r2) VALUES(?, ?, ?, ?);");
		ok = stmt && BindText(stmt.get(), 1, original) && BindText(stmt.get(), 2, details.subtype) &&
		     BindText(stmt.get(), 3, hasBiasResistors ? details.r1 : std::string{}) &&
		     BindText(stmt.get(), 4, hasBiasResistors ? details.r2 : std::string{}) &&
		     BoardStateSQLite::StepDone(sqldb, stmt.get());
	}
	if (!ok) return false;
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
	const size_t start = dielectric.find_first_not_of(" \t\r\n");
	const bool clear = start == std::string::npos;
	if (clear && !sqldb) { capacitorDielectrics.erase(original); return true; }
	if (clear ? readOnly : !EnsureDatabase(true)) return false;
	const std::string value = clear ? "" : dielectric.substr(start, dielectric.find_last_not_of(" \t\r\n") - start + 1);
	const bool ok = clear
	    ? BoardStateSQLite::ExecText1(sqldb, "DELETE FROM capacitor_dielectrics WHERE component=?;", original)
	    : BoardStateSQLite::ExecText2(sqldb, "INSERT OR REPLACE INTO capacitor_dielectrics(component, dielectric) VALUES(?, ?);",
	                                  original, value);
	if (!ok) return false;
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
	const bool clear = volts == 0.0;
	if (clear && !sqldb) { componentMaxVoltages.erase(original); return true; }
	if (clear ? readOnly : !EnsureDatabase(true)) return false;
	bool ok = false;
	if (clear) {
		ok = BoardStateSQLite::ExecText1(sqldb, "DELETE FROM component_max_voltages WHERE component=?;", original);
	} else {
		auto stmt = Prepare(sqldb, "INSERT OR REPLACE INTO component_max_voltages(component, volts) VALUES(?, ?);");
		ok = stmt && BindText(stmt.get(), 1, original) &&
		     sqlite3_bind_double(stmt.get(), 2, volts) == SQLITE_OK &&
		     BoardStateSQLite::StepDone(sqldb, stmt.get());
	}
	if (!ok) return false;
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
	const size_t start = tolerance.find_first_not_of(" \t\r\n");
	const bool clear = start == std::string::npos;
	if (clear && !sqldb) { componentTolerances.erase(original); return true; }
	if (clear ? readOnly : !EnsureDatabase(true)) return false;
	const std::string value = clear ? "" : tolerance.substr(start, tolerance.find_last_not_of(" \t\r\n") - start + 1);
	const bool ok = clear
	    ? BoardStateSQLite::ExecText1(sqldb, "DELETE FROM component_tolerances WHERE component=?;", original)
	    : BoardStateSQLite::ExecText2(sqldb, "INSERT OR REPLACE INTO component_tolerances(component, tolerance) VALUES(?, ?);",
	                                  original, value);
	if (!ok) return false;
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
	const bool clear = volts == 0.0;
	if (clear && !sqldb) { pinMaxVoltages.erase({component, number}); return true; }
	if (clear ? readOnly : !EnsureDatabase(true)) return false;
	bool ok = false;
	if (clear) {
		ok = BoardStateSQLite::ExecText2(sqldb, "DELETE FROM pin_max_voltages WHERE component=? AND number=?;", component, number);
	} else {
		auto stmt = Prepare(sqldb, "INSERT OR REPLACE INTO pin_max_voltages(component, number, volts) VALUES(?, ?, ?);");
		ok = stmt && BindText(stmt.get(), 1, component) && BindText(stmt.get(), 2, number) &&
		     sqlite3_bind_double(stmt.get(), 3, volts) == SQLITE_OK &&
		     BoardStateSQLite::StepDone(sqldb, stmt.get());
	}
	if (!ok) return false;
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
	if (!EnsureDatabase(true)) return false;
	if (!BoardStateSQLite::ExecTextInt(sqldb, "INSERT OR REPLACE INTO component_types(component, type) VALUES(?, ?);",
	                                   original, static_cast<int>(type))) return false;
	componentTypes[original] = type;
	return true;
}

bool BoardState::RemoveComponentType(const std::string &original) {
	if (!sqldb) { componentTypes.erase(original); return true; }
	if (readOnly) return false;
	if (!BoardStateSQLite::ExecText1(sqldb, "DELETE FROM component_types WHERE component=?;", original)) return false;
	componentTypes.erase(original);
	return true;
}

bool BoardState::SetComponentICDetails(const std::string &original, const std::string &name, const std::string &top_mark) {
	if (name.empty() && top_mark.empty()) return RemoveComponentICDetails(original);
	if (!EnsureDatabase(true)) return false;
	auto stmt = Prepare(sqldb, "INSERT OR REPLACE INTO component_ic_details(component, name, top_mark) VALUES(?, ?, ?);");
	const bool ok = stmt && BindText(stmt.get(), 1, original) && BindText(stmt.get(), 2, name) &&
	                BindText(stmt.get(), 3, top_mark) && BoardStateSQLite::StepDone(sqldb, stmt.get());
	if (!ok) return false;
	componentICDetails[original] = {name, top_mark};
	return true;
}

bool BoardState::RemoveComponentICDetails(const std::string &original) {
	if (!sqldb) { componentICDetails.erase(original); return true; }
	if (readOnly) return false;
	if (!BoardStateSQLite::ExecText1(sqldb, "DELETE FROM component_ic_details WHERE component=?;", original)) return false;
	componentICDetails.erase(original);
	return true;
}

bool BoardState::SetComponentSource(const std::string &original, const ComponentSource &source) {
	const bool empty = source.manufacturer.empty() && source.partNumber.empty();
	if (empty && !sqldb) { componentSources.erase(original); return true; }
	if (empty ? readOnly : !EnsureDatabase(true)) return false;
	bool ok = false;
	if (empty) {
		ok = BoardStateSQLite::ExecText1(sqldb, "DELETE FROM component_sources WHERE component=?;", original);
	} else {
		auto stmt = Prepare(sqldb, "INSERT OR REPLACE INTO component_sources(component, manufacturer, part_number) VALUES(?, ?, ?);");
		ok = stmt && BindText(stmt.get(), 1, original) && BindText(stmt.get(), 2, source.manufacturer) &&
		     BindText(stmt.get(), 3, source.partNumber) && BoardStateSQLite::StepDone(sqldb, stmt.get());
	}
	if (!ok) return false;
	if (empty) componentSources.erase(original);
	else componentSources[original] = source;
	return true;
}

bool BoardState::SetComponentMerge(const std::string &survivor, const std::string &absorbed, const ComponentOffset &offset) {
	if (survivor.empty() || absorbed.empty() || survivor == absorbed) return false;
	if (!EnsureDatabase(true)) return false;
	auto stmt = Prepare(sqldb, "INSERT OR REPLACE INTO component_merges(survivor, absorbed, dx, dy, angle, mirrored) VALUES(?, ?, ?, ?, ?, ?);");
	const bool ok = stmt && BindText(stmt.get(), 1, survivor) && BindText(stmt.get(), 2, absorbed) &&
	                sqlite3_bind_double(stmt.get(), 3, offset.dx) == SQLITE_OK &&
	                sqlite3_bind_double(stmt.get(), 4, offset.dy) == SQLITE_OK &&
	                sqlite3_bind_double(stmt.get(), 5, offset.angle) == SQLITE_OK &&
	                sqlite3_bind_int(stmt.get(), 6, offset.mirrored ? 1 : 0) == SQLITE_OK &&
	                BoardStateSQLite::StepDone(sqldb, stmt.get());
	if (!ok) return false;
	std::string oldSurvivor;
	for (const auto &merge : componentMerges) {
		if (merge.second == absorbed && merge.first != survivor) oldSurvivor = merge.first;
	}
	componentMerges.erase(std::remove_if(componentMerges.begin(), componentMerges.end(),
	    [&](const std::pair<std::string, std::string> &merge) { return merge.second == absorbed; }), componentMerges.end());
	componentMerges.emplace_back(survivor, absorbed);
	if (!oldSurvivor.empty() && std::none_of(componentMerges.begin(), componentMerges.end(),
	    [&](const std::pair<std::string, std::string> &merge) { return merge.first == oldSurvivor; })) {
		mergedComponentOffsets.erase(oldSurvivor);
	}
	mergedComponentOffsets[survivor] = offset;
	return true;
}

bool BoardState::RemoveComponentMerge(const std::string &survivor, const std::string &absorbed) {
	if (!sqldb) {
		componentMerges.erase(std::remove_if(componentMerges.begin(), componentMerges.end(),
		    [&](const std::pair<std::string, std::string> &merge) { return merge.first == survivor && merge.second == absorbed; }), componentMerges.end());
		if (std::none_of(componentMerges.begin(), componentMerges.end(),
		    [&](const std::pair<std::string, std::string> &merge) { return merge.first == survivor; })) {
			mergedComponentOffsets.erase(survivor);
		}
		return true;
	}
	if (readOnly) return false;
	if (!BoardStateSQLite::ExecText2(sqldb, "DELETE FROM component_merges WHERE survivor=? AND absorbed=?;",
	                                 survivor, absorbed)) return false;
	componentMerges.erase(std::remove_if(componentMerges.begin(), componentMerges.end(),
	    [&](const std::pair<std::string, std::string> &merge) { return merge.first == survivor && merge.second == absorbed; }), componentMerges.end());
	if (std::none_of(componentMerges.begin(), componentMerges.end(),
	    [&](const std::pair<std::string, std::string> &merge) { return merge.first == survivor; })) {
		mergedComponentOffsets.erase(survivor);
	}
	return true;
}

bool BoardState::SetTestPadSplit(const TestPadSplit &split, bool enabled) {
	if (!EnsureDatabase(true)) return false;
	const char *sql = enabled
	    ? "INSERT INTO test_pad_splits(source, detached, pin, x, y, radius, retained_x, retained_y) VALUES(?, ?, ?, ?, ?, ?, ?, ?);"
	    : "DELETE FROM test_pad_splits WHERE source=? AND detached=?;";
	auto stmt = Prepare(sqldb, sql);
	bool ok = stmt && BindText(stmt.get(), 1, split.source) && BindText(stmt.get(), 2, split.detached);
	if (ok && enabled) {
		ok = BindText(stmt.get(), 3, split.pin) &&
		     sqlite3_bind_double(stmt.get(), 4, split.x) == SQLITE_OK &&
		     sqlite3_bind_double(stmt.get(), 5, split.y) == SQLITE_OK &&
		     sqlite3_bind_double(stmt.get(), 6, split.radius) == SQLITE_OK &&
		     sqlite3_bind_double(stmt.get(), 7, split.retainedX) == SQLITE_OK &&
		     sqlite3_bind_double(stmt.get(), 8, split.retainedY) == SQLITE_OK;
	}
	const bool saved = ok && BoardStateSQLite::StepDone(sqldb, stmt.get()) && sqlite3_changes(sqldb) == 1;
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
	if (!sqldb) { netVoltages.erase(original); return true; }
	if (readOnly) return false;
	if (!BoardStateSQLite::ExecText1(sqldb, "DELETE FROM net_voltages WHERE net=?;", original)) return false;
	netVoltages.erase(original);
	return true;
}

bool BoardState::SetNetColor(const std::string &original, uint32_t color) {
	if (original.empty()) return false;
	if (color == 0u) return RemoveNetColor(original);
	if (!EnsureDatabase(true)) return false;
	auto stmt = Prepare(sqldb, "INSERT OR REPLACE INTO net_colors(net, color) VALUES(?, ?);");
	if (!stmt) return false;
	const bool ok =
	    BindText(stmt.get(), 1, original) &&
	    sqlite3_bind_int64(stmt.get(), 2, static_cast<sqlite3_int64>(color)) == SQLITE_OK &&
	    sqlite3_step(stmt.get()) == SQLITE_DONE;
	if (!ok) {
		SDL_LogError(SDL_LOG_CATEGORY_ERROR, "SetNetColor failed: %s", sqlite3_errmsg(sqldb));
		return false;
	}
	netColors[original] = color;
	return true;
}

bool BoardState::RemoveNetColor(const std::string &original) {
	if (!sqldb) { netColors.erase(original); return true; }
	if (readOnly) return false;
	if (!BoardStateSQLite::ExecText1(sqldb, "DELETE FROM net_colors WHERE net=?;", original)) return false;
	netColors.erase(original);
	return true;
}

bool BoardState::SetNetColorsBatch(const std::vector<std::pair<std::string, uint32_t>> &changes) {
	if (changes.empty()) return true;
	bool anyNonZero = false;
	for (const auto &entry : changes) {
		if (entry.first.empty()) return false;
		if (entry.second != 0u) anyNonZero = true;
	}
	if (!anyNonZero && !sqldb) {
		for (const auto &entry : changes) netColors.erase(entry.first);
		return true;
	}
	if (!anyNonZero && readOnly) return false;
	if (anyNonZero && !EnsureDatabase(true)) return false;
	if (!BoardStateSQLite::BeginSavepoint(sqldb, "net_colors_batch")) return false;
	auto upsert = Prepare(sqldb, "INSERT OR REPLACE INTO net_colors(net, color) VALUES(?, ?);");
	auto del    = Prepare(sqldb, "DELETE FROM net_colors WHERE net=?;");
	bool ok = upsert && del;
	for (const auto &entry : changes) {
		if (!ok) break;
		if (entry.second == 0u) {
			sqlite3_reset(del.get());
			sqlite3_clear_bindings(del.get());
			ok = BindText(del.get(), 1, entry.first) && sqlite3_step(del.get()) == SQLITE_DONE;
		} else {
			sqlite3_reset(upsert.get());
			sqlite3_clear_bindings(upsert.get());
			ok = BindText(upsert.get(), 1, entry.first) &&
			     sqlite3_bind_int64(upsert.get(), 2, static_cast<sqlite3_int64>(entry.second)) == SQLITE_OK &&
			     sqlite3_step(upsert.get()) == SQLITE_DONE;
		}
	}
	upsert.reset();
	del.reset();
	if (!BoardStateSQLite::FinishSavepoint(sqldb, "net_colors_batch", ok)) return false;
	if (!ok) return false;
	for (const auto &entry : changes) {
		if (entry.second == 0u) netColors.erase(entry.first);
		else netColors[entry.first] = entry.second;
	}
	return true;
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
	const bool populated = state == kRevisionPopulated;
	if (populated && !sqldb) { boardComponentStates.erase(original); return true; }
	if (populated ? readOnly : !EnsureDatabase(true)) return false;
	const bool ok = populated
	    ? BoardStateSQLite::ExecText1(sqldb, "DELETE FROM component_empty WHERE component=?;", original)
	    : BoardStateSQLite::ExecTextInt(sqldb, "INSERT OR REPLACE INTO component_empty(component, state) VALUES(?, ?);",
	                                    original, state);
	if (!ok) return false;
	if (populated) boardComponentStates.erase(original);
	else boardComponentStates[original] = state;
	return true;
}

bool BoardState::SetPinEmpty(const std::string &comp_original, const std::string &pin_number) {
	if (!EnsureDatabase(true)) return false;
	const std::string key = comp_original + ":" + pin_number;
	if (!BoardStateSQLite::ExecText1(sqldb, "INSERT OR IGNORE INTO pin_empty(pin) VALUES(?);", key)) return false;
	pinEmpty.insert(key);
	return true;
}

bool BoardState::RemovePinEmpty(const std::string &comp_original, const std::string &pin_number) {
	const std::string key = comp_original + ":" + pin_number;
	if (!sqldb) { pinEmpty.erase(key); return true; }
	if (readOnly) return false;
	if (!BoardStateSQLite::ExecText1(sqldb, "DELETE FROM pin_empty WHERE pin=?;", key)) return false;
	pinEmpty.erase(key);
	return true;
}

bool BoardState::SetTestPadOutline(const std::string &original, TestPadOutline shape) {
	if (original.empty() || (shape != kDefaultTestPadOutline && shape != kTestPadOutlineCircle &&
	                         shape != kTestPadOutlineSquare)) return false;
	const bool clear = shape == kDefaultTestPadOutline;
	if (clear && !sqldb) { testPadOutlines.erase(original); return true; }
	if (clear ? readOnly : !EnsureDatabase(true)) return false;
	const bool ok = clear
	    ? BoardStateSQLite::ExecText1(sqldb, "DELETE FROM test_pad_outlines WHERE component=?;", original)
	    : BoardStateSQLite::ExecTextInt(sqldb, "INSERT OR REPLACE INTO test_pad_outlines(component, shape) VALUES(?, ?);",
	                                    original, static_cast<int>(shape));
	if (!ok) return false;
	if (clear) testPadOutlines.erase(original);
	else testPadOutlines[original] = shape;
	return true;
}

bool BoardState::SetPinDeleted(const std::string &comp_original, const std::string &pin_number) {
	if (!EnsureDatabase(true)) return false;
	const std::string key = comp_original + ":" + pin_number;
	if (!BoardStateSQLite::ExecText1(sqldb, "INSERT OR IGNORE INTO pin_deleted(pin) VALUES(?);", key)) return false;
	pinDeleted.insert(key);
	return true;
}

bool BoardState::RemovePinDeleted(const std::string &comp_original, const std::string &pin_number) {
	const std::string key = comp_original + ":" + pin_number;
	if (!sqldb) { pinDeleted.erase(key); return true; }
	if (readOnly) return false;
	if (!BoardStateSQLite::ExecText1(sqldb, "DELETE FROM pin_deleted WHERE pin=?;", key)) return false;
	pinDeleted.erase(key);
	return true;
}

bool BoardState::SetPinRename(const std::string &comp_original, const std::string &pin_original, const std::string &alias) {
	if (!EnsureDatabase(true)) return false;
	const std::string key = comp_original + ":" + pin_original;
	if (!BoardStateSQLite::ExecText2(sqldb, "INSERT OR REPLACE INTO renames(type, original, alias) VALUES('pin', ?, ?);",
	                                 key, alias)) return false;
	pinRenames[key] = alias;
	return true;
}

bool BoardState::RemovePinRename(const std::string &comp_original, const std::string &pin_original) {
	const std::string key = comp_original + ":" + pin_original;
	if (!sqldb) { pinRenames.erase(key); return true; }
	if (readOnly) return false;
	if (!BoardStateSQLite::ExecText1(sqldb, "DELETE FROM renames WHERE type='pin' AND original=?;", key)) return false;
	pinRenames.erase(key);
	return true;
}

bool BoardState::SetPinFunction(const std::string &comp_original, const std::string &pin_original, const std::string &function) {
	if (!EnsureDatabase(true)) return false;
	const std::string key = comp_original + ":" + pin_original;
	if (!BoardStateSQLite::ExecText2(sqldb, "INSERT OR REPLACE INTO pin_functions(pin, function) VALUES(?, ?);",
	                                 key, function)) return false;
	pinFunctions[key] = function;
	return true;
}

bool BoardState::RemovePinFunction(const std::string &comp_original, const std::string &pin_original) {
	const std::string key = comp_original + ":" + pin_original;
	if (!sqldb) { pinFunctions.erase(key); return true; }
	if (readOnly) return false;
	if (!BoardStateSQLite::ExecText1(sqldb, "DELETE FROM pin_functions WHERE pin=?;", key)) return false;
	pinFunctions.erase(key);
	return true;
}

bool BoardState::SetComponentDatasheet(const std::string &comp_original, const std::string &path) {
	if (comp_original.empty()) return false;
	if (path.empty() && !sqldb) { componentDatasheets.erase(comp_original); return true; }
	if (path.empty() ? readOnly : !EnsureDatabase(true)) return false;
	const bool ok = path.empty()
	    ? BoardStateSQLite::ExecText1(sqldb, "DELETE FROM component_datasheets WHERE component=?;", comp_original)
	    : BoardStateSQLite::ExecText2(sqldb, "INSERT OR REPLACE INTO component_datasheets(component, path) VALUES(?, ?);",
	                                  comp_original, path);
	if (!ok) return false;
	if (path.empty()) componentDatasheets.erase(comp_original);
	else componentDatasheets[comp_original] = path;
	return true;
}

bool BoardState::SetDatasheetPinDescription(const std::string &comp_original, const std::string &pin_original,
                                            const std::string &description) {
	if (comp_original.empty() || pin_original.empty()) return false;
	const std::string key = comp_original + ":" + pin_original;
	if (description.empty() && !sqldb) { datasheetPinDescriptions.erase(key); return true; }
	if (description.empty() ? readOnly : !EnsureDatabase(true)) return false;
	const bool ok = description.empty()
	    ? BoardStateSQLite::ExecText1(sqldb, "DELETE FROM datasheet_pin_descriptions WHERE pin=?;", key)
	    : BoardStateSQLite::ExecText2(sqldb, "INSERT OR REPLACE INTO datasheet_pin_descriptions(pin, description) VALUES(?, ?);",
	                                  key, description);
	if (!ok) return false;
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
	if (!std::isfinite(offset.dx) || !std::isfinite(offset.dy) || !std::isfinite(offset.angle) ||
	    !std::isfinite(pivotX) || !std::isfinite(pivotY)) return false;
	if (!EnsureDatabase(true)) return false;

	// Explicit user pads are stored in absolute board coordinates. Advance them
	// with the offset so they still match the footprint when it is reconstructed.
	// Merged components replay component_merges onto all merged pins (includePins=true),
	// so their user_component_pins must stay at pre-merge coordinates to avoid double-transforming.
	const bool merged = mergedComponentOffsets.count(comp_original) != 0;
	const auto old = GetFootprintOffset(comp_original);
	const float dx = offset.dx - old.dx, dy = offset.dy - old.dy;
	// A reflection reverses the old rotation when composing the change of orientation.
	const bool reflect = offset.mirrored != old.mirrored;
	const float radians = (offset.angle - (reflect ? -old.angle : old.angle)) * std::acos(-1.f) / 180.f;
	const float cosine = std::cos(radians), sine = std::sin(radians);
	const bool hasPads = !merged && std::any_of(userComponentPins.begin(), userComponentPins.end(),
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
	if (!EnsureDatabase(true)) return false;
	static const char sql[] = "INSERT OR REPLACE INTO component_sizes("
	                          "component, w, h, outline_only, pin_scale, fixed_pins, pin_layout_w, pin_layout_h) VALUES(?, ?, ?, ?, ?, ?, ?, ?);";
	auto stmt = Prepare(sqldb, sql);
	const bool ok = stmt && BindText(stmt.get(), 1, comp_original) &&
	                sqlite3_bind_double(stmt.get(), 2, size.w) == SQLITE_OK &&
	                sqlite3_bind_double(stmt.get(), 3, size.h) == SQLITE_OK &&
	                sqlite3_bind_int(stmt.get(), 4, size.outlineOnly ? 1 : 0) == SQLITE_OK &&
	                sqlite3_bind_double(stmt.get(), 5, size.pinScale) == SQLITE_OK &&
	                sqlite3_bind_int(stmt.get(), 6, size.fixedPins ? 1 : 0) == SQLITE_OK &&
	                sqlite3_bind_double(stmt.get(), 7, size.pinLayoutW) == SQLITE_OK &&
	                sqlite3_bind_double(stmt.get(), 8, size.pinLayoutH) == SQLITE_OK &&
	                BoardStateSQLite::StepDone(sqldb, stmt.get());
	if (!ok) return false;
	componentSizes[comp_original] = size;
	return true;
}

bool BoardState::RemoveComponentSize(const std::string &comp_original) {
	if (!sqldb) { componentSizes.erase(comp_original); return true; }
	if (readOnly) return false;
	if (!BoardStateSQLite::ExecText1(sqldb, "DELETE FROM component_sizes WHERE component=?;", comp_original)) return false;
	componentSizes.erase(comp_original);
	return true;
}

namespace {
using PinAliases = std::unordered_map<std::string, std::string>;

bool WritePinAliases(sqlite3 *sqldb, const PinAliases &aliases) {
	for (const auto &alias : aliases) {
		const bool ok = alias.second.empty()
		    ? BoardStateSQLite::ExecText1(sqldb, "DELETE FROM renames WHERE type='pin' AND original=?;", alias.first)
		    : BoardStateSQLite::ExecText2(sqldb, "INSERT OR REPLACE INTO renames(type, original, alias) VALUES('pin', ?, ?);",
		                                  alias.first, alias.second);
		if (!ok) return false;
	}
	return true;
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
	if (!EnsureDatabase(true)) return false;
	if (!BoardStateSQLite::BeginSavepoint(sqldb, "rename_pins")) return false;
	const bool ok = WritePinAliases(sqldb, aliases);
	if (!BoardStateSQLite::FinishSavepoint(sqldb, "rename_pins", ok)) return false;
	ApplyPinAliases(pinRenames, aliases);
	return true;
}

bool BoardState::SetPinAlignments(const std::string &component, const PinAlignments &alignments,
                                  const std::unordered_map<std::string, std::string> &pinAliases) {
	if (!EnsureDatabase(true)) return false;
	if (!BoardStateSQLite::BeginSavepoint(sqldb, "fit_pads")) return false;
	bool ok = BoardStateSQLite::ExecText1(sqldb, "DELETE FROM aligned_pin_edges WHERE component=?;", component);
	if (ok && !alignments.empty()) {
		auto stmt = Prepare(sqldb, "INSERT INTO aligned_pin_edges(component,pin,edge,u,v,radius) VALUES(?,?,?,?,?,?);");
		ok = stmt && BindText(stmt.get(), 1, component);
		for (const auto &entry : alignments) {
			if (!ok) break;
			const auto &pad = entry.second;
			ok = sqlite3_reset(stmt.get()) == SQLITE_OK &&
			     BindText(stmt.get(), 2, entry.first) &&
			     sqlite3_bind_int(stmt.get(), 3, pad.edge) == SQLITE_OK &&
			     sqlite3_bind_double(stmt.get(), 4, pad.u) == SQLITE_OK &&
			     sqlite3_bind_double(stmt.get(), 5, pad.v) == SQLITE_OK &&
			     sqlite3_bind_double(stmt.get(), 6, pad.radius) == SQLITE_OK &&
			     BoardStateSQLite::StepDone(sqldb, stmt.get());
		}
	}
	ok = ok && WritePinAliases(sqldb, pinAliases);
	if (!BoardStateSQLite::FinishSavepoint(sqldb, "fit_pads", ok)) return false;
	ApplyPinAliases(pinRenames, pinAliases);
	if (alignments.empty()) pinAlignments.erase(component);
	else pinAlignments[component] = alignments;
	return true;
}

bool BoardState::SetComponentPackage(const std::string &comp_original, const std::string &package) {
	if (package.empty() && !sqldb) { componentPackages.erase(comp_original); return true; }
	if (package.empty() ? readOnly : !EnsureDatabase(true)) return false;
	const bool ok = package.empty()
	    ? BoardStateSQLite::ExecText1(sqldb, "DELETE FROM component_packages WHERE component=?;", comp_original)
	    : BoardStateSQLite::ExecText2(sqldb, "INSERT OR REPLACE INTO component_packages(component, package) VALUES(?, ?);",
	                                  comp_original, package);
	if (!ok) return false;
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
	if (net.empty() && !sqldb) return true;
	if (net.empty() ? readOnly : !EnsureDatabase(true)) return false;
	bool ok = false;
	if (net.empty()) {
		ok = BoardStateSQLite::ExecText2(sqldb, "DELETE FROM revision_pin_nets WHERE revision=?1 AND pin=?2;", revision, pinKey);
	} else {
		auto stmt = Prepare(sqldb, "INSERT OR REPLACE INTO revision_pin_nets(revision, pin, net) VALUES(?1, ?2, ?3);");
		ok = stmt && BindText(stmt.get(), 1, revision) && BindText(stmt.get(), 2, pinKey) &&
		     BindText(stmt.get(), 3, net) && BoardStateSQLite::StepDone(sqldb, stmt.get());
	}
	if (!ok) return false;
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
	auto stmt = Prepare(db, sql);
	return stmt && BindText(stmt.get(), 1, first.first) && BindText(stmt.get(), 2, first.second) &&
	       BindText(stmt.get(), 3, second.first) && BindText(stmt.get(), 4, second.second) &&
	       (!enabled || BindText(stmt.get(), 5, net)) &&
	       BoardStateSQLite::StepDone(db, stmt.get());
}

bool WritePinNet(sqlite3 *db, const std::string &key, const std::string &net) {
	return net.empty()
	    ? BoardStateSQLite::ExecText1(db, "DELETE FROM pin_nets WHERE pin=?;", key)
	    : BoardStateSQLite::ExecText2(db, "INSERT OR REPLACE INTO pin_nets(pin, net) VALUES(?, ?);", key, net);
}
}

bool BoardState::SetPadConnection(PadConnection connection, bool enabled, const std::string &resolvedNet) {
	auto &first = connection.first;
	auto &second = connection.second;
	if (first.first.empty() || first.second.empty() || second.first.empty() || second.second.empty() || first == second)
		return false;
	if (second < first) std::swap(first, second);
	if (!EnsureDatabase(true) || !WritePadConnection(sqldb, connection, enabled, resolvedNet)) return false;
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
	if (!EnsureDatabase(true)) return false;
	const std::array<std::string, 2> keys{{connection.first.first + ":" + connection.first.second,
	                                      connection.second.first + ":" + connection.second.second}};
	const auto values = net.empty() ? previousOverrides : std::array<std::string, 2>{{net, net}};
	if (!BoardStateSQLite::BeginSavepoint(sqldb, "pad_resolution")) return false;
	const bool ok = WritePinNet(sqldb, keys[0], values[0]) && WritePinNet(sqldb, keys[1], values[1]) &&
	                WritePadConnection(sqldb, connection, true, net);
	if (!BoardStateSQLite::FinishSavepoint(sqldb, "pad_resolution", ok)) return false;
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
	const std::string key = comp_original + ":" + pin_original;
	if (net_name.empty() && !sqldb) { pinNets.erase(key); return true; }
	if (net_name.empty() ? readOnly : !EnsureDatabase(true)) return false;
	if (!WritePinNet(sqldb, key, net_name)) return false;
	if (net_name.empty()) pinNets.erase(key);
	else pinNets[key] = net_name;
	return true;
}

bool BoardState::RemovePinNet(const std::string &comp_original, const std::string &pin_original) {
	return SetPinNet(comp_original, pin_original, "");
}

bool BoardState::SetComponentPinMetadata(const PinMetadataBatch &batch) {
	if (batch.empty()) return true;
	if (!EnsureDatabase(true)) return false;
	if (!BoardStateSQLite::BeginSavepoint(sqldb, "comp_pin_meta")) return false;

	bool ok = true;
	if (!batch.renames.empty()) {
		auto upsert = Prepare(sqldb, "INSERT OR REPLACE INTO renames(type, original, alias) VALUES('pin', ?, ?);");
		auto del    = Prepare(sqldb, "DELETE FROM renames WHERE type='pin' AND original=?;");
		ok = upsert && del;
		for (const auto &entry : batch.renames) {
			if (!ok) break;
			if (entry.second.empty()) {
				sqlite3_reset(del.get());
				sqlite3_clear_bindings(del.get());
				ok = BindText(del.get(), 1, entry.first) && sqlite3_step(del.get()) == SQLITE_DONE;
			} else {
				sqlite3_reset(upsert.get());
				sqlite3_clear_bindings(upsert.get());
				ok = BindText(upsert.get(), 1, entry.first) &&
				     BindText(upsert.get(), 2, entry.second) &&
				     sqlite3_step(upsert.get()) == SQLITE_DONE;
			}
		}
	}
	if (ok && !batch.functions.empty()) {
		auto upsert = Prepare(sqldb, "INSERT OR REPLACE INTO pin_functions(pin, function) VALUES(?, ?);");
		auto del    = Prepare(sqldb, "DELETE FROM pin_functions WHERE pin=?;");
		ok = upsert && del;
		for (const auto &entry : batch.functions) {
			if (!ok) break;
			if (entry.second.empty()) {
				sqlite3_reset(del.get());
				sqlite3_clear_bindings(del.get());
				ok = BindText(del.get(), 1, entry.first) && sqlite3_step(del.get()) == SQLITE_DONE;
			} else {
				sqlite3_reset(upsert.get());
				sqlite3_clear_bindings(upsert.get());
				ok = BindText(upsert.get(), 1, entry.first) &&
				     BindText(upsert.get(), 2, entry.second) &&
				     sqlite3_step(upsert.get()) == SQLITE_DONE;
			}
		}
	}
	if (ok && !batch.nets.empty()) {
		auto upsert = Prepare(sqldb, "INSERT OR REPLACE INTO pin_nets(pin, net) VALUES(?, ?);");
		auto del    = Prepare(sqldb, "DELETE FROM pin_nets WHERE pin=?;");
		ok = upsert && del;
		for (const auto &entry : batch.nets) {
			if (!ok) break;
			if (entry.second.empty()) {
				sqlite3_reset(del.get());
				sqlite3_clear_bindings(del.get());
				ok = BindText(del.get(), 1, entry.first) && sqlite3_step(del.get()) == SQLITE_DONE;
			} else {
				sqlite3_reset(upsert.get());
				sqlite3_clear_bindings(upsert.get());
				ok = BindText(upsert.get(), 1, entry.first) &&
				     BindText(upsert.get(), 2, entry.second) &&
				     sqlite3_step(upsert.get()) == SQLITE_DONE;
			}
		}
	}

	if (!BoardStateSQLite::FinishSavepoint(sqldb, "comp_pin_meta", ok)) return false;
	if (!ok) return false;

	auto applyMap = [](std::unordered_map<std::string, std::string> &dst,
	                   const std::unordered_map<std::string, std::string> &src) {
		for (const auto &entry : src) {
			if (entry.second.empty()) dst.erase(entry.first);
			else dst[entry.first] = entry.second;
		}
	};
	applyMap(pinRenames, batch.renames);
	applyMap(pinFunctions, batch.functions);
	applyMap(pinNets, batch.nets);
	return true;
}

bool BoardState::ClearComponentPinMetadata(const std::string &comp_original) {
	const std::string pinPrefix = comp_original + ":";
	auto erasePrefix = [&](std::unordered_map<std::string, std::string> &m) {
		for (auto it = m.begin(); it != m.end(); ) {
			const bool match = it->first.size() >= pinPrefix.size() &&
			                   it->first.compare(0, pinPrefix.size(), pinPrefix) == 0;
			it = match ? m.erase(it) : std::next(it);
		}
	};
	if (!sqldb) {
		erasePrefix(pinRenames);
		erasePrefix(pinFunctions);
		erasePrefix(pinNets);
		return true;
	}
	if (readOnly) return false;
	if (!BoardStateSQLite::BeginSavepoint(sqldb, "clear_pin_meta")) return false;
	const bool ok =
	    BoardStateSQLite::ExecText1(sqldb, "DELETE FROM renames WHERE type='pin' AND substr(original, 1, length(?1)) = ?1;", pinPrefix) &&
	    BoardStateSQLite::ExecText1(sqldb, "DELETE FROM pin_functions WHERE substr(pin, 1, length(?1)) = ?1;", pinPrefix) &&
	    BoardStateSQLite::ExecText1(sqldb, "DELETE FROM pin_nets WHERE substr(pin, 1, length(?1)) = ?1;", pinPrefix);
	if (!BoardStateSQLite::FinishSavepoint(sqldb, "clear_pin_meta", ok)) return false;
	if (!ok) return false;
	erasePrefix(pinRenames);
	erasePrefix(pinFunctions);
	erasePrefix(pinNets);
	return true;
}

bool BoardState::SetViewState(float scale, float dx, float dy, int rotation, int side) {
	if (!EnsureDatabase(true)) return false;
	auto stmt = Prepare(sqldb, "INSERT OR REPLACE INTO view_state(id, scale, dx, dy, rotation, side) VALUES(1, ?, ?, ?, ?, ?);");
	const bool ok = stmt &&
	                sqlite3_bind_double(stmt.get(), 1, scale) == SQLITE_OK &&
	                sqlite3_bind_double(stmt.get(), 2, dx) == SQLITE_OK &&
	                sqlite3_bind_double(stmt.get(), 3, dy) == SQLITE_OK &&
	                sqlite3_bind_int(stmt.get(), 4, rotation) == SQLITE_OK &&
	                sqlite3_bind_int(stmt.get(), 5, side) == SQLITE_OK &&
	                BoardStateSQLite::StepDone(sqldb, stmt.get());
	if (!ok) return false;
	viewState = {true, scale, dx, dy, rotation, side};
	return true;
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

