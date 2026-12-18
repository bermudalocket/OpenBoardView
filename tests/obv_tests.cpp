#include "platform.h" // Should be kept first

#include "Board.h"
#include "BoardState.h"
#include "ComponentFootprint.h"
#include "ComponentTypes.h"
#include "TransistorClassifier.h"
#include "annotations.h"
#include "imgui/imgui.h"
#include "sqlite3.h"
#include "utils.h"
#include "vectorhulls.h"

#include <cmath>
#include <cstdio>
#include <functional>
#include <iostream>
#include <limits>
#include <string>
#include <vector>

#ifndef _WIN32
#include <sys/stat.h>
#endif

namespace {

int g_failed = 0;

void Check(bool cond, const char *expr, const char *file, int line) {
	if (!cond) {
		std::cerr << "FAIL " << file << ":" << line << ": " << expr << "\n";
		++g_failed;
	}
}

#define EXPECT(expr) Check(static_cast<bool>(expr), #expr, __FILE__, __LINE__)

int QueryInt(sqlite3 *db, const char *sql) {
	sqlite3_stmt *stmt = nullptr;
	if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) return -1;
	const int val = sqlite3_step(stmt) == SQLITE_ROW ? sqlite3_column_int(stmt, 0) : -1;
	sqlite3_finalize(stmt);
	return val;
}

std::string QueryStr(sqlite3 *db, const char *sql) {
	sqlite3_stmt *stmt = nullptr;
	if (sqlite3_prepare_v2(db, sql, -1, &stmt, nullptr) != SQLITE_OK) return {};
	std::string val;
	if (sqlite3_step(stmt) == SQLITE_ROW) {
		const auto *t = reinterpret_cast<const char *>(sqlite3_column_text(stmt, 0));
		if (t) val = t;
	}
	sqlite3_finalize(stmt);
	return val;
}

struct TempDir {
	filesystem::path path;
	explicit TempDir(const char *suffix) {
		std::error_code ec;
		path = filesystem::temp_directory_path(ec) / (std::string("obv_tests_") + suffix);
		filesystem::remove_all(path, ec);
		filesystem::create_directories(path, ec);
	}
	~TempDir() {
		std::error_code ec;
		filesystem::remove_all(path, ec);
	}
};

void TestDatabaseFilename() {
	EXPECT(BoardState::DatabaseFilename("/dir/board.brd") == "/dir/board_brd.sqlite3");
	EXPECT(BoardState::DatabaseFilename("/dir/rev1.2/board") == "/dir/rev1.2/board.sqlite3");
	EXPECT(BoardState::DatabaseFilename("C:\\rev1.2\\board.fz") == "C:\\rev1.2\\board_fz.sqlite3");
	EXPECT(BoardState::DatabaseFilename("/dir/.hidden") == "/dir/.hidden.sqlite3");
}

void TestBoardStateAndAnnotationsPersistence() {
	TempDir tmp("persistence");
	const auto dir = tmp.path / "rev1.2";
	std::error_code ec;
	filesystem::create_directories(dir, ec);
	const std::string boardPath = (dir / "testboard").u8string();
	const std::string dbPath = BoardState::DatabaseFilename(boardPath);
	EXPECT(dbPath == (dir / "testboard.sqlite3").u8string());

	// Opening a board without a sidecar must not create a database file.
	{
		BoardState bs;
		bs.SetFilename(boardPath);
		EXPECT(bs.Load());
		EXPECT(bs.Database() == nullptr);

		Annotations anns;
		anns.Bind(&bs);
		anns.Load();
		EXPECT(anns.annotations.empty());
		EXPECT(!filesystem::exists(filesystem::u8path(dbPath), ec));
	}

	// PRAGMAs, Annotations injection + 15 KB note, voltages, multi-merge offset, batch pins, ghost purge, BOM cascade.
	{
		BoardState bs;
		bs.SetFilename(boardPath);
		EXPECT(bs.Load());

		Annotations anns;
		anns.Bind(&bs);
		anns.Load();

		std::string bigNote(15000, 'X');
		bigNote += " 'quoted' \"double\" \nline2";
		anns.Add(0, 123.5, 456.25, 130.5, 460.25, 2,
		         "3V3's; DROP TABLE annotations;--", "U1'test", "A'1", bigNote.c_str());
		EXPECT(bs.Database() != nullptr);
		EXPECT(QueryInt(bs.Database(), "PRAGMA foreign_keys;") == 1);
		EXPECT(QueryInt(bs.Database(), "PRAGMA busy_timeout;") == 5000);
		EXPECT(QueryInt(bs.Database(), "PRAGMA user_version;") == 14);
		EXPECT(QueryStr(bs.Database(), "PRAGMA journal_mode;") == "wal");

		anns.GenerateList();
		EXPECT(anns.annotations.size() == 1);
		if (!anns.annotations.empty()) {
			EXPECT(anns.annotations[0].net == "3V3's; DROP TABLE annotations;--");
			EXPECT(anns.annotations[0].part == "U1'test");
			EXPECT(anns.annotations[0].pin == "A'1");
			EXPECT(anns.annotations[0].note == bigNote);
			EXPECT(std::abs(anns.annotations[0].x - 123.5) < 1e-6);
			EXPECT(std::abs(anns.annotations[0].y - 456.25) < 1e-6);

			std::string updatedNote(14000, 'Y');
			updatedNote += " 'still safe'";
			anns.Update(anns.annotations[0].id, updatedNote.c_str());
			anns.UpdatePosition(anns.annotations[0].id, 200.25, 300.75);
			anns.UpdateAlign(anns.annotations[0].id, 0);
			anns.GenerateList();
			EXPECT(anns.annotations[0].note == updatedNote);
			EXPECT(std::abs(anns.annotations[0].lx - 200.25) < 1e-6);
			EXPECT(anns.annotations[0].align == 0);
		}

		// SetNetVoltage: set both, clear one, reject NaN, clear both.
		EXPECT(!bs.SetNetVoltage("V3V3", true, std::numeric_limits<float>::quiet_NaN(), false, 0.f));
		EXPECT(bs.SetNetVoltage("V3V3", true, 3.3f, true, 3.28f));
		EXPECT(bs.netVoltages.at("V3V3").has_expected && bs.netVoltages.at("V3V3").has_actual);
		EXPECT(bs.SetNetVoltage("V3V3", true, 3.3f, false, 0.f));
		EXPECT(bs.netVoltages.at("V3V3").has_expected && !bs.netVoltages.at("V3V3").has_actual);
		EXPECT(bs.SetNetVoltage("V3V3", false, 0.f, false, 0.f));
		EXPECT(bs.netVoltages.count("V3V3") == 0);
		EXPECT(bs.SetNetVoltage("V5V", true, 5.0f, false, 0.f));

		// Multi-merge SetComponentOffset.
		EXPECT(bs.SetComponentMerge("R1", "R2", {}));
		EXPECT(bs.SetComponentMerge("R1", "R3", {}));
		BoardState::ComponentOffset off{12.f, -8.f, 90.f, true};
		EXPECT(bs.SetComponentOffset("R1", off, 0.f, 0.f));
		EXPECT(bs.mergedComponentOffsets.at("R1").dx == 12.f);
		EXPECT(bs.mergedComponentOffsets.at("R1").mirrored == true);

		// Atomic selection persistence.
		EXPECT(bs.SetSelection({"R1", "U1"}, "U1:1"));

		// Batch pad upsert & remove.
		BoardState::UserComponent uc{"U_USER", 100.f, 200.f, 80.f, 40.f, 0, ""};
		EXPECT(bs.CreateUserComponent(uc, {}, kComponentTypeIC, true));
		std::vector<BoardState::UserComponentPin> batch;
		for (int i = 1; i <= 500; ++i) {
			batch.push_back({"U_USER", std::to_string(i), float(i), float(i * 2), 10.f});
		}
		EXPECT(bs.UpsertUserComponentPins(batch));
		EXPECT(bs.userComponentPins.size() == 500);
		EXPECT(bs.RemoveUserComponentPins("U_USER", {"1", "2", "500"}));
		EXPECT(bs.userComponentPins.size() == 497);

		// Ghost metadata purge vs undo preservation.
		EXPECT(bs.SetComponentRename("U_USER", "U_OLD_ALIAS"));
		EXPECT(bs.SetComponentMeasurement("U_USER", "10k"));
		EXPECT(bs.SetPinNet("U_USER", "3", "GND"));
		EXPECT(bs.RemoveUserComponentWithPins("U_USER"));
		EXPECT(bs.CreateUserComponent(uc, {}, kComponentTypeCount, false));
		EXPECT(bs.componentRenames.count("U_USER") == 1);
		EXPECT(bs.RemoveUserComponentWithPins("U_USER"));
		EXPECT(bs.CreateUserComponent(uc, {}, kComponentTypeResistor, true));
		EXPECT(bs.componentRenames.count("U_USER") == 0);
		EXPECT(bs.componentMeasurements.count("U_USER") == 0);
		EXPECT(bs.pinNets.count("U_USER:3") == 0);
		EXPECT(bs.componentTypes.at("U_USER") == kComponentTypeResistor);

		// CreateUserBGA case-insensitive cross-table collision check.
		BoardState::UserBGA collidingBga;
		collidingBga.name = "u_user";
		EXPECT(!bs.CreateUserBGA(collidingBga, {}));
		BoardState::UserBGA okBga;
		okBga.name = "U_BGA1";
		EXPECT(bs.CreateUserBGA(okBga, {{"U_BGA1", "A1", 10.f, 20.f, 5.f}}));

		// Multi-merge offset retention across RemoveComponentMerge.
		EXPECT(bs.SetComponentMerge("R1", "R4", off));
		EXPECT(bs.SetComponentMerge("R1", "R5", off));
		EXPECT(bs.RemoveComponentMerge("R1", "R4"));
		EXPECT(bs.mergedComponentOffsets.count("R1") == 1);
		EXPECT(bs.RemoveComponentMerge("R1", "R5"));
		EXPECT(bs.mergedComponentOffsets.count("R1") == 1); // R2/R3 still merged into R1
		BoardState::ComponentOffset cOff{7.f, -3.f, 0.f, false};
		EXPECT(bs.SetComponentMerge("C1", "C2", cOff));
		EXPECT(bs.mergedComponentOffsets.count("C1") == 1);
		EXPECT(bs.RemoveComponentMerge("C1", "C2"));
		EXPECT(bs.mergedComponentOffsets.count("C1") == 0);

		// Revision component state must reject nonexistent revisions and kRevisionDefault.
		EXPECT(!bs.SetRevisionComponentState("NoSuchRev", "R1", BoardState::kRevisionAbsent));
		EXPECT(bs.AddRevision("RevA"));
		EXPECT(bs.SetRevisionComponentState("RevA", "R1", BoardState::kRevisionAbsent));
		EXPECT(!bs.SetRevisionComponentState("RevA", "R1", BoardState::kRevisionDefault));
		EXPECT(bs.RemoveRevisionComponentState("RevA", "R1"));

		// Clearing fields on a fresh board without a sidecar must succeed without creating a .sqlite3 file.
		{
			const std::string freshBoard = (tmp.path / "nosidecar.brd").string();
			BoardState fresh;
			fresh.SetFilename(freshBoard);
			EXPECT(fresh.Load());
			EXPECT(fresh.RemoveComponentRename("R1"));
			EXPECT(fresh.RemoveNetRename("GND"));
			EXPECT(fresh.RemoveComponentMerge("R1", "R2"));
			EXPECT(fresh.Database() == nullptr);
			EXPECT(!std::filesystem::exists(BoardState::DatabaseFilename(freshBoard)));
		}

		// BOM save + DeleteBOMPart + ON DELETE CASCADE + undo restore with explicit ID.
		BoardState::BOMPart bom;
		bom.reference = "U1";
		bom.type = kComponentTypeIC;
		bom.metadata.source = {"TI", "TPS5430"};
		bom.pins["1"] = {"VIN", "Input supply", 36.0};
		EXPECT(bs.SaveBOMPart(bom));
		EXPECT(bs.bomParts.size() == 1);
		const auto savedBom = bs.bomParts[0];
		EXPECT(savedBom.id > 0);
		EXPECT(QueryInt(bs.Database(), "SELECT COUNT(*) FROM bom_part_pins;") == 1);
		EXPECT(bs.DeleteBOMPart(savedBom.id));
		EXPECT(bs.bomParts.empty());
		EXPECT(QueryInt(bs.Database(), "SELECT COUNT(*) FROM bom_part_pins;") == 0);
		EXPECT(bs.SaveBOMPart(savedBom));
		EXPECT(bs.bomParts.size() == 1 && bs.bomParts[0].id == savedBom.id);
		EXPECT(QueryInt(bs.Database(), "SELECT COUNT(*) FROM bom_part_pins;") == 1);
	}

	// Reload check (including clearing stale referenceShapes).
	{
		BoardState bs;
		bs.SetFilename(boardPath);
		bs.referenceShapes[999] = {};
		EXPECT(bs.Load());
		EXPECT(bs.referenceShapes.empty());
		EXPECT(bs.netVoltages.count("V3V3") == 0);
		EXPECT(bs.netVoltages.at("V5V").has_expected && !bs.netVoltages.at("V5V").has_actual);
		EXPECT(bs.mergedComponentOffsets.at("R1").dx == 12.f);
		EXPECT(bs.selectedComponents.size() == 2 && bs.selectedPin == "U1:1");
		EXPECT(bs.componentRenames.count("U_USER") == 0);
		EXPECT(bs.pinNets.count("U_USER:3") == 0);
		EXPECT(bs.bomParts.size() == 1);

		Annotations anns;
		anns.Bind(&bs);
		anns.Load();
		EXPECT(anns.annotations.size() == 1);
		if (!anns.annotations.empty()) EXPECT(anns.annotations[0].note.size() > 14000);
	}

#ifndef _WIN32
	// Read-only sidecar opens and loads cleanly, writes rejected.
	{
		sqlite3 *raw = nullptr;
		EXPECT(sqlite3_open(dbPath.c_str(), &raw) == SQLITE_OK);
		EXPECT(sqlite3_exec(raw, "PRAGMA journal_mode=DELETE;", nullptr, nullptr, nullptr) == SQLITE_OK);
		sqlite3_close(raw);

		EXPECT(chmod(dbPath.c_str(), 0444) == 0);
		BoardState bs;
		bs.SetFilename(boardPath);
		EXPECT(bs.Load());
		EXPECT(bs.IsReadOnly());
		EXPECT(!bs.SetNetVoltage("V5V", true, 12.f, false, 0.f));
		EXPECT(!bs.DeleteBOMPart(bs.bomParts.empty() ? 1 : bs.bomParts[0].id));
		bs.Close();
		EXPECT(chmod(dbPath.c_str(), 0644) == 0);
	}
#endif

	// Future schema version (> 14) must be rejected cleanly.
	{
		sqlite3 *raw = nullptr;
		EXPECT(sqlite3_open(dbPath.c_str(), &raw) == SQLITE_OK);
		EXPECT(sqlite3_exec(raw, "PRAGMA user_version=99;", nullptr, nullptr, nullptr) == SQLITE_OK);
		sqlite3_close(raw);

		BoardState bs;
		bs.SetFilename(boardPath);
		EXPECT(!bs.Load());
		EXPECT(bs.Database() == nullptr);
	}
}

void TestFormatMeasurementAndVoltage() {
	EXPECT(FormatMeasurement("100uF") == "100\xCE\xBC" "F");
	EXPECT(FormatMeasurement("4.7 uH") == "4.7 \xCE\xBC" "H");
	EXPECT(FormatMeasurement("10uA") == "10\xCE\xBC" "A");
	EXPECT(FormatMeasurement("10k") == "10k\xCE\xA9");
	EXPECT(FormatMeasurement("4R7") == "4R7\xCE\xA9");
	EXPECT(FormatMeasurement("0") == "0\xCE\xA9");
	EXPECT(FormatMeasurement("buffer") == "buffer");
	EXPECT(FormatMeasurement("quad") == "quad");
	EXPECT(FormatMeasurement("actual") == "actual");
	EXPECT(FormatMeasurement("UV") == "UV");
	EXPECT(FormatMeasurement("k") == "k");
	EXPECT(FormatMeasurement("M") == "M");
	EXPECT(FormatMeasurement("R") == "R");
	EXPECT(FormatMeasurement(".") == ".");
	EXPECT(FormatVoltage(3.3) == "3.3 V");
}

void TestClassification() {
	EXPECT(ClassifyByRefdes("LED1") == kComponentTypeLED);
	EXPECT(ClassifyByRefdes("L1") == kComponentTypeInductor);
	EXPECT(ClassifyByRefdes("FL2") == kComponentTypeEMIFilter);
	EXPECT(ClassifyByRefdes("FB10") == kComponentTypeFerriteBead);
	EXPECT(ClassifyByRefdes("F1") == kComponentTypeFuse);
	EXPECT(ClassifyByRefdes("CN3") == kComponentTypeConnector);
	EXPECT(ClassifyByRefdes("C12") == kComponentTypeCapacitor);
	EXPECT(ClassifyByRefdes("tp4") == kComponentTypeTestPad);
	EXPECT(ClassifyByRefdes("r100") == kComponentTypeResistor);
	EXPECT(ClassifyByRefdes("U5") == kComponentTypeIC);
	EXPECT(ClassifyByRefdes("Q2") == kComponentTypeTransistor);
	EXPECT(ClassifyByRefdes("Z1") == kComponentTypeZenerDiode);
	EXPECT(ClassifyByRefdes("D3") == kComponentTypeDiode);
	EXPECT(ClassifyByRefdes("...") == kComponentTypeDummy);

	EXPECT(DiodeAnodeIndex(kComponentTypeDiode, "") == 0);
	EXPECT(DiodeAnodeIndex(kComponentTypeSchottkyDiode, "DIODE") == 1);
	EXPECT(DiodeAnodeIndex(kComponentTypeResistor, "diode") == -1);

	Net gnd; gnd.name = "AGND_AUDIO"; ClassifyNetPowerGround(gnd);
	EXPECT(gnd.is_ground && gnd.is_analog_ground && !gnd.is_power);
	Net pwr; pwr.name = "+3.3V_ALW"; ClassifyNetPowerGround(pwr);
	EXPECT(!pwr.is_ground && pwr.is_power);
	Net rail; rail.name = "1V8_S0"; ClassifyNetPowerGround(rail);
	EXPECT(!rail.is_ground && rail.is_power);
	Net sig; sig.name = "I2C_SDA"; ClassifyNetPowerGround(sig);
	EXPECT(!sig.is_ground && !sig.is_power);
}

void TestVectorHulls() {
	// Negative-coordinate rectangle MBB must remain finite and enclose input.
	std::vector<ImVec2> negRect = {
	    ImVec2(-100.f, -50.f), ImVec2(-20.f, -50.f),
	    ImVec2(-20.f, -10.f),  ImVec2(-100.f, -10.f),
	};
	auto box = VHMBBCalculate(negRect, 5.0);
	float minX = 1e30f, maxX = -1e30f, minY = 1e30f, maxY = -1e30f;
	for (const auto &pt : box) {
		EXPECT(std::isfinite(pt.x) && std::isfinite(pt.y));
		minX = std::min(minX, pt.x);
		maxX = std::max(maxX, pt.x);
		minY = std::min(minY, pt.y);
		maxY = std::max(maxY, pt.y);
	}
	EXPECT(minX <= -100.f && maxX >= -20.f);
	EXPECT(minY <= -50.f && maxY >= -10.f);

	// MinimumPadPitch.
	EXPECT(std::abs(MinimumPadPitch({{0.f, 0.f}, {20.f, 0.f}, {40.f, 0.f}}, 100.f) - 20.f) < 1e-4f);
	EXPECT(MinimumPadPitch({{0.f, 0.f}}, 50.f) == 50.f);
	EXPECT(MinimumPadPitch({{0.f, 0.f}, {std::numeric_limits<float>::quiet_NaN(), 0.f}}, 50.f) == 0.f);
}

void TestTransistorClassifier() {
	// NPN with base = 0, emitter = 2 (higher Vf), collector = 1.
	{
		transistor::Matrix m{};
		m.r[0][1] = {false, 0.65};
		m.r[0][2] = {false, 0.70};
		auto res = transistor::Classify(m);
		EXPECT(res.device == transistor::Device::NPN);
		EXPECT(res.legBaseGate == 0);
		EXPECT(res.legEmitterSource == 2);
		EXPECT(res.legCollectorDrain == 1);
	}
	// Enhancement MOSFET: gate = 1 isolated, body diode 0 -> 2.
	{
		transistor::Matrix m{};
		m.r[0][2] = {false, 0.55};
		auto res = transistor::Classify(m);
		EXPECT(res.device == transistor::Device::NMOSorPMOS);
		EXPECT(res.legBaseGate == 1);
		EXPECT(res.legAnode == 0);
		EXPECT(res.legCathode == 2);
	}
	// Resistive / latched gate: conducts both ways.
	{
		transistor::Matrix m{};
		m.r[0][1] = {false, 0.05};
		m.r[1][0] = {false, 0.05};
		auto res = transistor::Classify(m);
		EXPECT(res.device == transistor::Device::Resistive);
	}
	// Open / unknown.
	{
		transistor::Matrix m{};
		auto res = transistor::Classify(m);
		EXPECT(res.device == transistor::Device::Unknown);
	}
}

void TestAddComponentFootprints() {
	using namespace AddComponent;

	// Helper invariants: TrimRefdes, ValidIdentifier, ValidLength, BallRowLabel, DefaultQfnSideCounts.
	EXPECT(TrimRefdes("   \t\r\n ") == "");
	EXPECT(TrimRefdes("  U12A \t\n") == "U12A");
	EXPECT(TrimRefdes("U 12") == "U 12");

	EXPECT(ValidIdentifier("U100_A"));
	EXPECT(!ValidIdentifier("U1:1"));
	EXPECT(!ValidIdentifier(std::string("U1\x01", 3)));
	EXPECT(!ValidIdentifier(std::string("U1\x7f", 3)));

	EXPECT(ValidLength(0.1f));
	EXPECT(ValidLength(100000.f));
	EXPECT(!ValidLength(0.09f));
	EXPECT(!ValidLength(100000.1f));
	EXPECT(!ValidLength(std::numeric_limits<float>::quiet_NaN()));
	EXPECT(!ValidLength(std::numeric_limits<float>::infinity()));
	EXPECT(!ValidLength(-10.f));

	EXPECT(BallRowLabel(-1) == "");
	EXPECT(BallRowLabel(0) == "A");
	EXPECT(BallRowLabel(7) == "H");
	EXPECT(BallRowLabel(8) == "J");  // skips I
	EXPECT(BallRowLabel(12) == "N"); // skips O
	EXPECT(BallRowLabel(13) == "P"); // skips Q
	EXPECT(BallRowLabel(14) == "R"); // skips S
	EXPECT(BallRowLabel(19) == "Y"); // skips X, Z
	EXPECT(BallRowLabel(20) == "AA");
	EXPECT(BallRowLabel(21) == "AB");
	EXPECT(BallRowLabel(39) == "AY");
	EXPECT(BallRowLabel(40) == "BA");

	EXPECT((DefaultQfnSideCounts(-5, 0) == std::array<int, 4>{0, 0, 0, 0}));
	EXPECT((DefaultQfnSideCounts(0, 0) == std::array<int, 4>{0, 0, 0, 0}));
	for (int corner = 0; corner < 4; ++corner) {
		for (int count = 4; count <= 19; ++count) {
			const auto sides = DefaultQfnSideCounts(count, corner);
			EXPECT(sides[0] + sides[1] + sides[2] + sides[3] == count);
			EXPECT(std::abs(sides[0] - sides[2]) <= 1);
			EXPECT(std::abs(sides[1] - sides[3]) <= 1);
		}
	}
	EXPECT((DefaultQfnSideCounts(16, -1) == std::array<int, 4>{4, 4, 4, 4}));
	EXPECT((DefaultQfnSideCounts(16, 99) == std::array<int, 4>{4, 4, 4, 4}));

	auto verifyFootprintInvariants = [](const ComponentFootprint &fp, bool checkNonOverlap, bool checkInsideBody) {
		EXPECT(!fp.pads.empty());
		EXPECT(std::isfinite(fp.body.w) && fp.body.w > 0.f);
		EXPECT(std::isfinite(fp.body.h) && fp.body.h > 0.f);
		std::unordered_set<std::string> seen;
		for (const auto &pad : fp.pads) {
			EXPECT(pad.comp_name == fp.body.name);
			EXPECT(!pad.number.empty());
			EXPECT(seen.insert(pad.number).second);
			EXPECT(std::isfinite(pad.x) && std::isfinite(pad.y));
			EXPECT(std::isfinite(pad.diameter) && pad.diameter > 0.f);
			if (checkInsideBody) {
				EXPECT(std::abs(pad.x) + pad.diameter <= fp.body.w * 0.5f + 0.01f);
				EXPECT(std::abs(pad.y) + pad.diameter <= fp.body.h * 0.5f + 0.01f);
			}
		}
		if (checkNonOverlap) {
			for (size_t i = 0; i < fp.pads.size(); ++i) {
				for (size_t j = i + 1; j < fp.pads.size(); ++j) {
					const float dx = fp.pads[i].x - fp.pads[j].x;
					const float dy = fp.pads[i].y - fp.pads[j].y;
					const float dist = std::hypot(dx, dy);
					const float minDist = fp.pads[i].diameter + fp.pads[j].diameter;
					EXPECT(dist + 1e-3f >= minDist);
				}
			}
		}
	};

	// All 13 built-in package presets + lookup.
	EXPECT(FindPackagePreset("soic-8") != nullptr);
	EXPECT(FindPackagePreset("SOT-23-6") != nullptr);
	EXPECT(FindPackagePreset("nonexistent") == nullptr);
	EXPECT(FindPackagePreset(nullptr) == nullptr);
	for (const auto &preset : PackagePresets()) {
		ComponentDraft draft;
		draft.body.name = "  U1  ";
		ApplyPackagePreset(draft, preset);
		ComponentFootprint fp;
		const char *err = BuildComponentFootprint(draft, fp);
		EXPECT(err == nullptr);
		EXPECT(fp.body.name == "U1");
		EXPECT(static_cast<int>(fp.pads.size()) == preset.count);
		verifyFootprintInvariants(fp, true, true);
	}

	// Horizontal / Vertical layouts, auto-fit pitch, single non-numeric pad, bottom-side mirroring, invalid firstPosition.
	{
		ComponentDraft draft;
		draft.body.name = "TP1";
		draft.layout = PadLayout::Horizontal;
		draft.pinCount = 1;
		draft.firstLabel = "GND";
		draft.pitch = -5.f; // ignored for 1 pad
		ComponentFootprint fp;
		EXPECT(BuildComponentFootprint(draft, fp) == nullptr);
		EXPECT(fp.pads.size() == 1 && fp.pads[0].number == "GND");
		EXPECT(fp.pads[0].x == 0.f && fp.pads[0].y == 0.f);

		// Multi-pad requires numeric suffix.
		draft.pinCount = 2;
		draft.pitch = 0.f;
		EXPECT(BuildComponentFootprint(draft, fp) != nullptr);

		// Zero-padded rollover & invalid 10-digit suffix.
		draft.pinCount = 4;
		draft.firstLabel = "P08";
		EXPECT(BuildComponentFootprint(draft, fp) == nullptr);
		EXPECT(fp.pads[0].number == "P08" && fp.pads[1].number == "P09" &&
		       fp.pads[2].number == "P10" && fp.pads[3].number == "P11");
		EXPECT(fp.pads[0].x < fp.pads[3].x); // Left -> Right on top side
		verifyFootprintInvariants(fp, true, true);

		// Bottom side mirrors X only.
		ComponentDraft bottomDraft = draft;
		bottomDraft.body.side = kBoardSideBottom;
		ComponentFootprint bottomFp;
		EXPECT(BuildComponentFootprint(bottomDraft, bottomFp) == nullptr);
		for (size_t i = 0; i < fp.pads.size(); ++i) {
			EXPECT(std::abs(bottomFp.pads[i].x + fp.pads[i].x) < 1e-4f);
			EXPECT(std::abs(bottomFp.pads[i].y - fp.pads[i].y) < 1e-4f);
		}

		// High 9-digit rollover works; 10 digits rejected.
		draft.pinCount = 2;
		draft.firstLabel = "P999999999";
		EXPECT(BuildComponentFootprint(draft, fp) == nullptr);
		EXPECT(fp.pads[0].number == "P999999999" && fp.pads[1].number == "P1000000000");
		draft.firstLabel = "P1000000000";
		EXPECT(BuildComponentFootprint(draft, fp) != nullptr);

		// Out-of-range firstPosition rejected on single-row layouts.
		draft.firstLabel = "1";
		draft.firstPosition = 2;
		EXPECT(BuildComponentFootprint(draft, fp) != nullptr);
		draft.firstPosition = -1;
		EXPECT(BuildComponentFootprint(draft, fp) != nullptr);

		// Vertical layout reverses with firstPosition = 1.
		draft.layout = PadLayout::Vertical;
		draft.pinCount = 3;
		draft.firstPosition = 0;
		ComponentFootprint v0, v1;
		EXPECT(BuildComponentFootprint(draft, v0) == nullptr);
		draft.firstPosition = 1;
		EXPECT(BuildComponentFootprint(draft, v1) == nullptr);
		EXPECT(v0.pads[0].y > v0.pads[2].y); // Top -> Bottom in board coords (+Y is up)
		EXPECT(v1.pads[0].y < v1.pads[2].y); // Bottom -> Top
		verifyFootprintInvariants(v0, true, true);

		// Max-count (256) auto-fit single-row on a tiny body stays finite and non-overlapping.
		draft.layout = PadLayout::Horizontal;
		draft.pinCount = kMaxPads;
		draft.body.w = 10.f;
		draft.body.h = 5.f;
		draft.pitch = 0.f;
		draft.firstPosition = 0;
		EXPECT(BuildComponentFootprint(draft, fp) == nullptr);
		EXPECT(static_cast<int>(fp.pads.size()) == kMaxPads);
		verifyFootprintInvariants(fp, false, true);
		for (size_t i = 1; i < fp.pads.size(); ++i) {
			EXPECT(fp.pads[i].x - fp.pads[i - 1].x + 1e-4f >= fp.pads[i].diameter + fp.pads[i - 1].diameter);
		}
		draft.pinCount = kMaxPads + 1;
		EXPECT(BuildComponentFootprint(draft, fp) != nullptr);
	}

	// TwoRows layout: all 4 corners, odd count, explicit rowSpacing, validation errors.
	{
		ComponentDraft draft;
		draft.body.name = "U2";
		ApplyPackagePreset(draft, *FindPackagePreset("SOIC-8"));
		// Corner 0 = Top-Left, 1 = Top-Right, 2 = Bottom-Right, 3 = Bottom-Left (board +Y is up).
		const float expectedSignX[4] = {-1.f, 1.f, 1.f, -1.f};
		const float expectedSignY[4] = {1.f, 1.f, -1.f, -1.f};
		for (int corner = 0; corner < 4; ++corner) {
			draft.firstPosition = corner;
			ComponentFootprint fp;
			EXPECT(BuildComponentFootprint(draft, fp) == nullptr);
			EXPECT(fp.pads.size() == 8);
			EXPECT(fp.pads[0].x * expectedSignX[corner] > 0.f);
			EXPECT(fp.pads[0].y * expectedSignY[corner] > 0.f);
			// Pin 8 sits on the opposite row directly across from Pin 1.
			EXPECT(std::abs(fp.pads[7].x - fp.pads[0].x) < 1e-4f);
			EXPECT(std::abs(fp.pads[7].y + fp.pads[0].y) < 1e-4f);
			verifyFootprintInvariants(fp, true, true);
		}
	}
	{
		ComponentDraft draft;
		draft.body.name = "U2";
		ApplyPackagePreset(draft, *FindPackagePreset("SOIC-8"));
		ComponentFootprint fp;
		draft.pinCount = 1;
		EXPECT(BuildComponentFootprint(draft, fp) != nullptr);
		draft.pinCount = 8;
		draft.rowSpacing = -1.f;
		EXPECT(BuildComponentFootprint(draft, fp) != nullptr);
		draft.rowSpacing = std::numeric_limits<float>::quiet_NaN();
		EXPECT(BuildComponentFootprint(draft, fp) != nullptr);
		draft.rowSpacing = 5.4f * kMilsPerMm; // explicit gull-wing row spacing > body.h is allowed
		EXPECT(BuildComponentFootprint(draft, fp) == nullptr);
		EXPECT(std::abs(std::abs(fp.pads[0].y - fp.pads[7].y) - draft.rowSpacing) < 1e-3f);
		draft.pitch = 0.f; // TwoRows does not support auto-fit pitch
		EXPECT(BuildComponentFootprint(draft, fp) != nullptr);
	}

	// QFN (FourSides): StartQfn, all 4 corners CCW winding, custom side counts with zero-pin edges, exposed pad clearance & collisions.
	{
		ComponentDraft draft;
		draft.body.name = "U_QFN";
		StartQfn(draft);
		ComponentFootprint fp;
		EXPECT(BuildComponentFootprint(draft, fp) == nullptr);
		EXPECT(fp.pads.size() == 16);
		verifyFootprintInvariants(fp, true, true);

		// Verify CCW winding from each corner on top side:
		// Corner 0 (TL): left edge top->bottom (y decreases in board coords).
		// Corner 1 (TR): top edge right->left (x decreases).
		// Corner 2 (BR): right edge bottom->top (y increases).
		// Corner 3 (BL): bottom edge left->right (x increases).
		for (int corner = 0; corner < 4; ++corner) {
			draft.firstPosition = corner;
			EXPECT(BuildComponentFootprint(draft, fp) == nullptr);
			if (corner == 0) EXPECT(fp.pads[0].x < 0.f && fp.pads[0].y > fp.pads[3].y);
			if (corner == 1) EXPECT(fp.pads[0].y > 0.f && fp.pads[0].x > fp.pads[3].x);
			if (corner == 2) EXPECT(fp.pads[0].x > 0.f && fp.pads[0].y < fp.pads[3].y);
			if (corner == 3) EXPECT(fp.pads[0].y < 0.f && fp.pads[0].x < fp.pads[3].x);
		}

		// Asymmetric & zero-count edges.
		draft.firstPosition = 0;
		draft.pinCount = 8;
		draft.qfnOverrideSides = true;
		draft.qfnSideCounts = {4, 0, 4, 0};
		EXPECT(BuildComponentFootprint(draft, fp) == nullptr);
		EXPECT(fp.pads.size() == 8);
		verifyFootprintInvariants(fp, true, true);

		// Side count sum mismatch & negative side count rejected.
		draft.qfnSideCounts = {4, 1, 4, 0};
		EXPECT(BuildComponentFootprint(draft, fp) != nullptr);
		draft.qfnSideCounts = {-1, 3, 3, 3};
		EXPECT(BuildComponentFootprint(draft, fp) != nullptr);

		// Manual body too small rejected.
		draft.qfnOverrideSides = false;
		draft.pinCount = 16;
		draft.qfnManualSize = true;
		draft.body.w = 1.f * kMilsPerMm;
		draft.body.h = 1.f * kMilsPerMm;
		EXPECT(BuildComponentFootprint(draft, fp) != nullptr);

		// Small 4-pin QFN with exposed pad (including microscopic manual body): exposed pad MUST NOT overlap perimeter pads!
		StartQfn(draft);
		draft.body.name = "U_QFN4";
		draft.pinCount = 4;
		draft.pitch = 1.5f * kMilsPerMm;
		draft.qfnExposedPad = true;
		draft.qfnExposedPadLabel = "EP";
		EXPECT(BuildComponentFootprint(draft, fp) == nullptr);
		EXPECT(fp.pads.size() == 5);
		EXPECT(fp.pads.back().number == "EP");
		verifyFootprintInvariants(fp, true, true);

		draft.qfnManualSize = true;
		draft.body.w = 0.2f;
		draft.body.h = 0.2f;
		draft.pitch = 0.1f;
		EXPECT(BuildComponentFootprint(draft, fp) == nullptr);
		verifyFootprintInvariants(fp, true, true);
		draft.qfnManualSize = false;
		draft.pitch = 1.5f * kMilsPerMm;

		// Exposed pad label collision (case-insensitive) & invalid identifier rejected.
		draft.firstLabel = "P1";
		draft.qfnExposedPadLabel = "p1";
		EXPECT(BuildComponentFootprint(draft, fp) != nullptr);
		draft.qfnExposedPadLabel = "EP:1";
		EXPECT(BuildComponentFootprint(draft, fp) != nullptr);
		draft.qfnExposedPadLabel = "   ";
		EXPECT(BuildComponentFootprint(draft, fp) != nullptr);

		// Less than 4 perimeter pins rejected for QFN.
		draft.qfnExposedPad = false;
		draft.pinCount = 3;
		EXPECT(BuildComponentFootprint(draft, fp) != nullptr);
	}

	// BallGrid (BGA): corners, JEDEC labels, max 4096 balls, exact-minimum explicit size float32 tolerance, invalid inputs.
	{
		ComponentDraft draft;
		draft.body.name = "U_BGA";
		draft.layout = PadLayout::BallGrid;
		draft.rows = 4;
		draft.cols = 5;
		draft.ballPitchMm = 0.8f;
		draft.ballDiameterMm = 0.4f;
		draft.ballMarginMm = 0.2f; // exact minimum margin == diameter / 2
		ComponentFootprint fp;
		EXPECT(BuildComponentFootprint(draft, fp) == nullptr);
		EXPECT(fp.pads.size() == 20);
		EXPECT(fp.pads.front().number == "A1" && fp.pads.back().number == "D5");
		verifyFootprintInvariants(fp, true, true);

		// Margin below diameter / 2 rejected.
		draft.ballMarginMm = 0.19f;
		EXPECT(BuildComponentFootprint(draft, fp) != nullptr);
		draft.ballMarginMm = 0.4f;

		// All 4 A1 corners.
		const float signX[4] = {-1.f, 1.f, 1.f, -1.f};
		const float signY[4] = {1.f, 1.f, -1.f, -1.f};
		for (int corner = 0; corner < 4; ++corner) {
			draft.firstPosition = corner;
			EXPECT(BuildComponentFootprint(draft, fp) == nullptr);
			EXPECT(fp.pads[0].number == "A1");
			EXPECT(fp.pads[0].x * signX[corner] > 0.f);
			EXPECT(fp.pads[0].y * signY[corner] > 0.f);
		}
		draft.firstPosition = 4;
		EXPECT(BuildComponentFootprint(draft, fp) != nullptr);
		draft.firstPosition = 0;

		// Explicit BGA exact-minimum sizes across float32-tricky dimensions (including max 64x64 = 4096).
		draft.explicitBgaSize = true;
		const int gridSizes[] = {1, 16, 41, 64};
		for (int n : gridSizes) {
			draft.rows = n;
			draft.cols = n;
			draft.ballPitchMm = 0.8f;
			draft.ballDiameterMm = 0.4f;
			draft.bgaWidthMm = (n - 1) * draft.ballPitchMm + draft.ballDiameterMm;
			draft.bgaHeightMm = draft.bgaWidthMm;
			EXPECT(BuildComponentFootprint(draft, fp) == nullptr);
			EXPECT(static_cast<int>(fp.pads.size()) == n * n);
			verifyFootprintInvariants(fp, n <= 16, true);
			// Slightly too small must be rejected.
			draft.bgaWidthMm -= 0.05f;
			EXPECT(BuildComponentFootprint(draft, fp) != nullptr);
		}

		// Exceeding 4,096 balls or 256 rows/cols or diameter > pitch rejected.
		draft.explicitBgaSize = false;
		draft.rows = 256; draft.cols = 16; // max 4096 with 256 rows -> last label "MT16"
		draft.ballPitchMm = 0.5f; draft.ballDiameterMm = 0.25f; draft.ballMarginMm = 0.25f;
		EXPECT(BuildComponentFootprint(draft, fp) == nullptr);
		EXPECT(fp.pads.size() == 4096 && fp.pads.back().number == "MT16");
		draft.rows = 65; draft.cols = 65;
		EXPECT(BuildComponentFootprint(draft, fp) != nullptr);
		draft.rows = 257; draft.cols = 1;
		EXPECT(BuildComponentFootprint(draft, fp) != nullptr);
		draft.rows = 0; draft.cols = 4;
		EXPECT(BuildComponentFootprint(draft, fp) != nullptr);
		draft.rows = 4; draft.cols = 4;
		draft.ballDiameterMm = 0.9f;
		EXPECT(BuildComponentFootprint(draft, fp) != nullptr);
		draft.ballDiameterMm = std::numeric_limits<float>::quiet_NaN();
		EXPECT(BuildComponentFootprint(draft, fp) != nullptr);
		draft.ballDiameterMm = 0.25f;
		draft.ballMarginMm = std::numeric_limits<float>::infinity();
		EXPECT(BuildComponentFootprint(draft, fp) != nullptr);
	}

	// End-to-end persistence round-trip: BuildComponentFootprint -> BoardState::CreateUserComponent -> Reload.
	{
		TempDir tmp("addcomp");
		const std::string boardPath = (tmp.path / "addcomp.brd").string();

		ComponentDraft qfnDraft;
		qfnDraft.body.name = "  U_QFN16 ";
		qfnDraft.body.side = kBoardSideBottom;
		qfnDraft.body.revision = "RevB";
		StartQfn(qfnDraft);
		qfnDraft.qfnExposedPad = true;
		qfnDraft.qfnExposedPadLabel = "EP";
		ComponentFootprint qfnFp;
		EXPECT(BuildComponentFootprint(qfnDraft, qfnFp) == nullptr);
		const float cx = 1234.5f, cy = -567.25f;
		qfnFp.body.x = cx;
		qfnFp.body.y = cy;
		for (auto &pad : qfnFp.pads) {
			pad.x += cx;
			pad.y += cy;
		}

		{
			BoardState bs;
			bs.SetFilename(boardPath);
			EXPECT(bs.Load());
			EXPECT(bs.AddRevision("RevB"));
			EXPECT(bs.CreateUserComponent(qfnFp.body, qfnFp.pads, kComponentTypeIC, true));
			EXPECT(bs.Close());
		}
		{
			BoardState bs;
			bs.SetFilename(boardPath);
			EXPECT(bs.Load());
			EXPECT(bs.userComponents.size() == 1);
			if (!bs.userComponents.empty()) {
				const auto &saved = bs.userComponents[0];
				EXPECT(saved.name == "U_QFN16");
				EXPECT(saved.side == kBoardSideBottom);
				EXPECT(saved.revision == "RevB");
				EXPECT(std::abs(saved.x - cx) < 1e-3f && std::abs(saved.y - cy) < 1e-3f);
				EXPECT(std::abs(saved.w - qfnFp.body.w) < 1e-3f && std::abs(saved.h - qfnFp.body.h) < 1e-3f);
			}
			EXPECT(bs.userComponentPins.size() == 17);
		}
	}
}

} // namespace

int main() {
	const std::pair<const char *, std::function<void()>> tests[] = {
	    {"DatabaseFilename", TestDatabaseFilename},
	    {"BoardStateAndAnnotationsPersistence", TestBoardStateAndAnnotationsPersistence},
	    {"FormatMeasurementAndVoltage", TestFormatMeasurementAndVoltage},
	    {"Classification", TestClassification},
	    {"VectorHulls", TestVectorHulls},
	    {"TransistorClassifier", TestTransistorClassifier},
	    {"AddComponentFootprints", TestAddComponentFootprints},
	};
	for (const auto &t : tests) {
		const int before = g_failed;
		t.second();
		std::cout << (g_failed == before ? "[PASS] " : "[FAIL] ") << t.first << "\n";
	}
	if (g_failed > 0) {
		std::cerr << g_failed << " assertion(s) failed.\n";
		return 1;
	}
	return 0;
}
