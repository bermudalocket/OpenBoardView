#include "platform.h" // Should be kept first

#include "Board.h"
#include "BoardState.h"
#include "ComponentFootprint.h"
#include "ComponentSnap.h"
#include "ComponentTypes.h"
#include "DuplicateNet.h"
#include "FineTune.h"
#include "NetColor.h"
#include "TransistorClassifier.h"
#include "annotations.h"
#include "imgui/imgui.h"
#include "sqlite3.h"
#include "utils.h"
#include "vectorhulls.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <functional>
#include <iostream>
#include <limits>
#include <string>
#include <string_view>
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
		EXPECT(QueryInt(bs.Database(), "PRAGMA user_version;") == 16);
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

void TestFbgaFootprints() {
	using namespace AddComponent;

	// 1. All 13 JEDEC FBGA presets build cleanly with exact ball counts and in-bounds non-overlapping pads
	{
		const size_t expectedCounts[] = {24, 60, 64, 78, 84, 96, 100, 102, 144, 170, 180, 190, 256};
		const auto &presets = FbgaPresets();
		EXPECT(presets.size() == 13);
		EXPECT(FindFbgaPreset("fbga-78 (13x9)") != nullptr);
		EXPECT(FindFbgaPreset("GDDR6") != nullptr);
		EXPECT(FindFbgaPreset("GDDR6X") != nullptr);
		EXPECT(FindFbgaPreset("GDDR5") != nullptr);
		EXPECT(FindFbgaPreset("GDDR5X") != nullptr);
		EXPECT(FindFbgaPreset("DDR5 x16") != nullptr);
		EXPECT(FindFbgaPreset("does-not-exist") == nullptr);

		for (size_t i = 0; i < presets.size(); ++i) {
			ComponentDraft draft;
			draft.body.name = "U_FBGA";
			ApplyFbgaPreset(draft, presets[i]);
			ComponentFootprint fp;
			EXPECT(BuildComponentFootprint(draft, fp) == nullptr);
			EXPECT(fp.pads.size() == expectedCounts[i]);
			const float halfW = fp.body.w * 0.5f + 0.01f;
			const float halfH = fp.body.h * 0.5f + 0.01f;
			for (const auto &pad : fp.pads) {
				EXPECT(std::abs(pad.x) + pad.diameter <= halfW);
				EXPECT(std::abs(pad.y) + pad.diameter <= halfH);
			}
		}
	}

	// 2. StartFbga defaults to 8x8 fine-pitch (0.5 mm) 64-ball FBGA
	{
		ComponentDraft draft;
		draft.body.name = "U1";
		StartFbga(draft);
		ComponentFootprint fp;
		EXPECT(BuildComponentFootprint(draft, fp) == nullptr);
		EXPECT(fp.pads.size() == 64);
		EXPECT(fp.pads.front().number == "A1");
		EXPECT(fp.pads.back().number == "H8");
	}

	// 3. JEDEC GDDR6 (FBGA-180: 18x14, A-V, 0.75 mm pitch, cols 6-9 blank), GDDR5, GDDR5X, DDR5, and split X/Y pitch
	{
		ComponentDraft draft;
		draft.body.name = "U_GDDR6";
		const auto *p180 = FindFbgaPreset("GDDR6");
		EXPECT(p180 != nullptr);
		if (p180) {
			EXPECT(std::string(p180->name) == "FBGA-180 (18x14)");
			ApplyFbgaPreset(draft, *p180);
			EXPECT(!draft.bgaSplitPitch);
			ComponentFootprint fp;
			EXPECT(BuildComponentFootprint(draft, fp) == nullptr);
			EXPECT(fp.pads.size() == 180);
			EXPECT(fp.pads.front().number == "A1");
			EXPECT(fp.pads.back().number == "V14");
			// A1 -> A2 spacing == 0.75 mm; A1 -> B1 spacing == 0.75 mm; cols 6-9 and skipped letter S omitted
			const BoardState::UserComponentPin *a1 = nullptr, *a2 = nullptr, *b1 = nullptr, *v14 = nullptr;
			bool hasBlankCol = false;
			for (const auto &pad : fp.pads) {
				if (pad.number == "A1") a1 = &pad;
				if (pad.number == "A2") a2 = &pad;
				if (pad.number == "B1") b1 = &pad;
				if (pad.number == "V14") v14 = &pad;
				if (pad.number == "A6" || pad.number == "A7" || pad.number == "A8" || pad.number == "A9" ||
				    pad.number == "V6" || pad.number == "S1")
					hasBlankCol = true;
			}
			EXPECT(a1 && a2 && b1 && v14 && !hasBlankCol);
			if (a1 && a2 && b1) {
				EXPECT(std::abs((a2->x - a1->x) - 0.75f * kMilsPerMm) < 0.01f);
				EXPECT(std::abs((a1->y - b1->y) - 0.75f * kMilsPerMm) < 0.01f);
			}
		}

		// GDDR5 (170-ball, A-U), GDDR5X (190-ball, A-W), DDR5 x16 (102-ball, A-U)
		{
			ComponentDraft g5;
			g5.body.name = "U_GDDR5";
			ApplyFbgaPreset(g5, *FindFbgaPreset("GDDR5"));
			ComponentFootprint fp;
			EXPECT(BuildComponentFootprint(g5, fp) == nullptr);
			EXPECT(fp.pads.size() == 170 && fp.pads.back().number == "U14");

			ComponentDraft g5x;
			g5x.body.name = "U_GDDR5X";
			ApplyFbgaPreset(g5x, *FindFbgaPreset("GDDR5X"));
			EXPECT(BuildComponentFootprint(g5x, fp) == nullptr);
			EXPECT(fp.pads.size() == 190 && fp.pads.back().number == "W14");

			ComponentDraft d5;
			d5.body.name = "U_DDR5";
			ApplyFbgaPreset(d5, *FindFbgaPreset("DDR5 x16"));
			EXPECT(BuildComponentFootprint(d5, fp) == nullptr);
			EXPECT(fp.pads.size() == 102 && fp.pads.back().number == "U9");
		}

		// Split X/Y pitch (0.75 mm col pitch, 0.80 mm row pitch) and min-pitch diameter rejection
		{
			ComponentDraft split;
			split.body.name = "U_SPLIT";
			StartFbga(split);
			split.rows = 6;
			split.cols = 6;
			split.bgaSplitPitch = true;
			split.ballPitchMm = 0.75f;
			split.ballPitchYMm = 0.80f;
			split.ballDiameterMm = 0.45f;
			split.explicitBgaSize = false;
			ComponentFootprint fp;
			EXPECT(BuildComponentFootprint(split, fp) == nullptr);
			const BoardState::UserComponentPin *a1 = nullptr, *a2 = nullptr, *b1 = nullptr;
			for (const auto &pad : fp.pads) {
				if (pad.number == "A1") a1 = &pad;
				if (pad.number == "A2") a2 = &pad;
				if (pad.number == "B1") b1 = &pad;
			}
			EXPECT(a1 && a2 && b1);
			if (a1 && a2 && b1) {
				EXPECT(std::abs((a2->x - a1->x) - 0.75f * kMilsPerMm) < 0.01f);
				EXPECT(std::abs((a1->y - b1->y) - 0.80f * kMilsPerMm) < 0.01f);
			}
			split.ballDiameterMm = 0.78f; // > 0.75 mm col pitch even though < 0.80 mm row pitch
			EXPECT(BuildComponentFootprint(split, fp) != nullptr);
		}
	}

	// 4. Blank row/column validation and manual omitted balls
	{
		ComponentDraft draft;
		draft.body.name = "U_DEPOP";
		StartFbga(draft);
		draft.rows = 4;
		draft.cols = 4;
		// Omit all 4 corners
		draft.bgaOmittedBalls = {{0, 0}, {0, 3}, {3, 0}, {3, 3}, {99, 99}}; // out-of-range safely ignored
		ComponentFootprint fp;
		EXPECT(BuildComponentFootprint(draft, fp) == nullptr);
		EXPECT(fp.pads.size() == 12);
		EXPECT(fp.pads.front().number == "A2");
		EXPECT(fp.pads.back().number == "D3");

		// Blank rows 2-3 (B-C) on top of omitted corners -> 4 remaining balls (A2, A3, D2, D3)
		draft.bgaBlankRows = true;
		draft.bgaBlankRowStart = 2;
		draft.bgaBlankRowEnd = 3;
		EXPECT(BuildComponentFootprint(draft, fp) == nullptr);
		EXPECT(fp.pads.size() == 4);

		// Invalid blank row range
		draft.bgaBlankRowEnd = 5;
		EXPECT(BuildComponentFootprint(draft, fp) != nullptr);
		draft.bgaBlankRowStart = 3;
		draft.bgaBlankRowEnd = 2;
		EXPECT(BuildComponentFootprint(draft, fp) != nullptr);

		// Blanking every row must be rejected
		draft.bgaBlankRowStart = 1;
		draft.bgaBlankRowEnd = 4;
		EXPECT(BuildComponentFootprint(draft, fp) != nullptr);

		// Manually omitting every ball must be rejected
		draft.bgaBlankRows = false;
		draft.rows = 2;
		draft.cols = 2;
		draft.bgaOmittedBalls = {{0, 0}, {0, 1}, {1, 0}, {1, 1}};
		EXPECT(BuildComponentFootprint(draft, fp) != nullptr);
	}

	// 5. SQLite round-trip persistence of depopulated FBGA-96
	{
		TempDir tmp("fbga96");
		const std::string boardPath = (tmp.path / "ddr4.brd").string();
		ComponentDraft draft;
		draft.body.name = "U_DDR4";
		ApplyFbgaPreset(draft, *FindFbgaPreset("FBGA-96 (16x9)"));
		ComponentFootprint fp;
		EXPECT(BuildComponentFootprint(draft, fp) == nullptr);
		EXPECT(fp.pads.size() == 96);
		{
			BoardState bs;
			bs.SetFilename(boardPath);
			EXPECT(bs.Load());
			EXPECT(bs.CreateUserComponent(fp.body, fp.pads, kComponentTypeIC, true));
			EXPECT(bs.Close());
		}
		{
			BoardState bs;
			bs.SetFilename(boardPath);
			EXPECT(bs.Load());
			EXPECT(bs.userComponents.size() == 1);
			EXPECT(bs.userComponentPins.size() == 96);
		}
	}
}

void TestQfnMultiExposedFootprints() {
	using namespace AddComponent;

	auto verifyNonOverlappingInBounds = [](const ComponentFootprint &fp) {
		EXPECT(!fp.pads.empty());
		const float halfW = fp.body.w * 0.5f + 0.01f;
		const float halfH = fp.body.h * 0.5f + 0.01f;
		std::unordered_set<std::string> seen;
		for (const auto &pad : fp.pads) {
			EXPECT(seen.insert(pad.number).second);
			EXPECT(std::isfinite(pad.x) && std::isfinite(pad.y));
			EXPECT(std::isfinite(pad.diameter) && pad.diameter > 0.f);
			EXPECT(std::abs(pad.x) + pad.diameter <= halfW);
			EXPECT(std::abs(pad.y) + pad.diameter <= halfH);
		}
		for (size_t i = 0; i < fp.pads.size(); ++i) {
			for (size_t j = i + 1; j < fp.pads.size(); ++j) {
				const float dist = std::hypot(fp.pads[i].x - fp.pads[j].x, fp.pads[i].y - fp.pads[j].y);
				EXPECT(dist + 1e-3f >= fp.pads[i].diameter + fp.pads[j].diameter);
			}
		}
	};

	// 1. All 10 QFN presets build cleanly with exact pad counts and valid geometry
	{
		const size_t expectedCounts[] = {17, 21, 22, 25, 29, 33, 36, 41, 49, 65};
		const auto &presets = QfnPresets();
		EXPECT(presets.size() == 10);
		EXPECT(FindQfnPreset("QFN-26+3EP (4x4 mm)") != nullptr);
		EXPECT(FindQfnPreset("DrMOS") != nullptr);
		EXPECT(FindQfnPreset("Power stage") != nullptr);
		EXPECT(FindQfnPreset("does-not-exist") == nullptr);
		for (size_t i = 0; i < presets.size(); ++i) {
			ComponentDraft draft;
			draft.body.name = "U_QFN_PRESET";
			ApplyQfnPreset(draft, presets[i]);
			ComponentFootprint fp;
			EXPECT(BuildComponentFootprint(draft, fp) == nullptr);
			EXPECT(fp.pads.size() == expectedCounts[i]);
			verifyNonOverlappingInBounds(fp);
		}
	}

	// 2. QFN-26+3EP (8/5/8/5 + 1 left, 2 right EPs): exact geometry, labels, and bottom-side mirroring
	{
		ComponentDraft draft;
		draft.body.name = "PQ1";
		ApplyQfnPreset(draft, *FindQfnPreset("DrMOS"));
		EXPECT(draft.pinCount == 26);
		EXPECT(draft.qfnOverrideSides);
		EXPECT((draft.qfnSideCounts == std::array<int, 4>{8, 5, 8, 5}));
		EXPECT(EffectiveQfnExposedPadLayout(draft) == QfnExposedPadLayout::ThreeLeftTwoRight);
		EXPECT(QfnExposedPadCount(draft) == 3);

		ComponentFootprint fp;
		EXPECT(BuildComponentFootprint(draft, fp) == nullptr);
		EXPECT(fp.pads.size() == 29);
		EXPECT(fp.pads[0].number == "1");
		EXPECT(fp.pads[25].number == "26");
		EXPECT(fp.pads[26].number == "EP1");
		EXPECT(fp.pads[27].number == "EP2");
		EXPECT(fp.pads[28].number == "EP3");
		// EP1 on left centered vertically; EP2 top-right (+Y is up in board coords); EP3 bottom-right.
		EXPECT(fp.pads[26].x < 0.f && std::abs(fp.pads[26].y) < 1e-4f);
		EXPECT(fp.pads[27].x > 0.f && fp.pads[27].y > 0.f);
		EXPECT(fp.pads[28].x > 0.f && fp.pads[28].y < 0.f);
		EXPECT(std::abs(fp.pads[27].x - fp.pads[28].x) < 1e-4f);
		EXPECT(std::abs(fp.pads[27].y + fp.pads[28].y) < 1e-4f);
		verifyNonOverlappingInBounds(fp);

		// Bottom side mirrors X only
		ComponentDraft bottomDraft = draft;
		bottomDraft.body.side = kBoardSideBottom;
		ComponentFootprint bottomFp;
		EXPECT(BuildComponentFootprint(bottomDraft, bottomFp) == nullptr);
		for (size_t i = 0; i < fp.pads.size(); ++i) {
			EXPECT(std::abs(bottomFp.pads[i].x + fp.pads[i].x) < 1e-4f);
			EXPECT(std::abs(bottomFp.pads[i].y - fp.pads[i].y) < 1e-4f);
		}
	}

	// 3. All QfnExposedPadLayout variants across square, rectangular, and tiny bodies
	{
		const std::pair<QfnExposedPadLayout, int> layouts[] = {
		    {QfnExposedPadLayout::None, 0},
		    {QfnExposedPadLayout::Single, 1},
		    {QfnExposedPadLayout::TwoSideBySide, 2},
		    {QfnExposedPadLayout::TwoStacked, 2},
		    {QfnExposedPadLayout::ThreeLeftTwoRight, 3},
		    {QfnExposedPadLayout::ThreeTwoLeftRight, 3},
		    {QfnExposedPadLayout::ThreeTopTwoBottom, 3},
		    {QfnExposedPadLayout::ThreeTwoTopBottom, 3},
		    {QfnExposedPadLayout::FourGrid, 4},
		    {QfnExposedPadLayout::CustomGrid, 6},
		};
		const std::pair<float, float> bodies[] = {
		    {5.0f * kMilsPerMm, 5.0f * kMilsPerMm},
		    {6.0f * kMilsPerMm, 3.5f * kMilsPerMm},
		    {3.5f * kMilsPerMm, 6.0f * kMilsPerMm},
		};
		for (const auto &[w, h] : bodies) {
			for (const auto &[layout, expectedEp] : layouts) {
				ComponentDraft draft;
				draft.body.name = "U_EP";
				StartQfn(draft);
				draft.pinCount = 16;
				draft.qfnManualSize = true;
				draft.body.w = w;
				draft.body.h = h;
				draft.qfnExposedPadLayout = layout;
				draft.qfnExposedPad = layout != QfnExposedPadLayout::None;
				draft.qfnExposedPadRows = 2;
				draft.qfnExposedPadCols = 3;
				ComponentFootprint fp;
				EXPECT(BuildComponentFootprint(draft, fp) == nullptr);
				EXPECT(static_cast<int>(fp.pads.size()) == 16 + expectedEp);
				verifyNonOverlappingInBounds(fp);
			}
		}

		// Tiny 0.2 x 0.2 mil 4-pin QFN with 3-pad split remains non-overlapping & in-bounds
		ComponentDraft tiny;
		tiny.body.name = "U_TINY";
		StartQfn(tiny);
		tiny.pinCount = 4;
		tiny.qfnManualSize = true;
		tiny.body.w = 0.2f;
		tiny.body.h = 0.2f;
		tiny.pitch = 0.1f;
		tiny.qfnExposedPadLayout = QfnExposedPadLayout::ThreeLeftTwoRight;
		tiny.qfnExposedPad = true;
		ComponentFootprint fp;
		EXPECT(BuildComponentFootprint(tiny, fp) == nullptr);
		EXPECT(fp.pads.size() == 7);
		verifyNonOverlappingInBounds(fp);
	}

	// 4. Exposed pad labeling: sequential after perimeter, numeric start, zero-padded rollover, collisions, invalid grid
	{
		ComponentDraft draft;
		draft.body.name = "U_LBL";
		ApplyQfnPreset(draft, *FindQfnPreset("DrMOS"));
		ComponentFootprint fp;

		// Continue after perimeter pins: 27, 28, 29 (even if qfnExposedPadLabel is blank)
		draft.qfnExposedPadContinueNumbering = true;
		draft.qfnExposedPadLabel = "   ";
		EXPECT(BuildComponentFootprint(draft, fp) == nullptr);
		EXPECT(fp.pads[26].number == "27" && fp.pads[27].number == "28" && fp.pads[28].number == "29");

		// Prefixed perimeter pins continue with prefix: P27, P28, P29
		draft.firstLabel = "P01";
		EXPECT(BuildComponentFootprint(draft, fp) == nullptr);
		EXPECT(fp.pads[26].number == "P27" && fp.pads[27].number == "P28" && fp.pads[28].number == "P29");

		// Explicit numeric / zero-padded exposed pad label
		draft.firstLabel = "1";
		draft.qfnExposedPadContinueNumbering = false;
		draft.qfnExposedPadLabel = "27";
		EXPECT(BuildComponentFootprint(draft, fp) == nullptr);
		EXPECT(fp.pads[26].number == "27" && fp.pads[27].number == "28" && fp.pads[28].number == "29");

		draft.qfnExposedPadLabel = "EP09";
		EXPECT(BuildComponentFootprint(draft, fp) == nullptr);
		EXPECT(fp.pads[26].number == "EP09" && fp.pads[27].number == "EP10" && fp.pads[28].number == "EP11");

		// Collision with perimeter pin rejected
		draft.qfnExposedPadLabel = "25";
		EXPECT(BuildComponentFootprint(draft, fp) != nullptr);

		// >9 trailing digits rejected for multi-EP
		draft.qfnExposedPadLabel = "EP1234567890";
		EXPECT(BuildComponentFootprint(draft, fp) != nullptr);

		// Invalid custom grid dimensions rejected
		draft.qfnExposedPadLabel = "EP";
		draft.qfnExposedPadLayout = QfnExposedPadLayout::CustomGrid;
		draft.qfnExposedPadRows = 0;
		draft.qfnExposedPadCols = 2;
		EXPECT(BuildComponentFootprint(draft, fp) != nullptr);
		draft.qfnExposedPadRows = 2;
		draft.qfnExposedPadCols = kMaxQfnExposedGrid + 1;
		EXPECT(BuildComponentFootprint(draft, fp) != nullptr);
		draft.qfnExposedPadRows = 1;
		draft.qfnExposedPadCols = 1;
		EXPECT(BuildComponentFootprint(draft, fp) == nullptr);
		EXPECT(fp.pads.size() == 27 && fp.pads.back().number == "EP");
	}
}

void TestNetColorsAndGradients() {
	// 1. Packing, unpacking, hex, ring, and mask alpha scaling
	{
		const uint32_t redOpaque = PackABGR(0xFF, 0x20, 0x10, 0xFF);
		EXPECT(ABGRToHexString(redOpaque) == "#FF2010");
		const uint32_t semi = WithAlpha(redOpaque, 0x80);
		EXPECT(ABGRToHexString(semi) == "#FF201080");
		EXPECT(RingColorForNetColor(semi) == redOpaque);

		float r, g, b, a;
		UnpackABGRFloat(semi, r, g, b, a);
		EXPECT(std::abs(r - 1.0f) < 1e-4f);
		EXPECT(std::abs(g - 32.0f / 255.0f) < 1e-4f);
		EXPECT(std::abs(b - 16.0f / 255.0f) < 1e-4f);
		EXPECT(std::abs(a - 128.0f / 255.0f) < 1e-4f);

		// Dark-theme selectedMaskPins (0x4FFFFFFF in ABGR): alpha 0x80 must dim smoothly, not vanish via bitwise AND!
		const uint32_t masked = ApplyPinMasksToNetColor(semi, 0x4FFFFFFFu, 0u);
		const uint32_t maskedA = (masked >> 24) & 0xFFu;
		EXPECT(maskedA >= 35u && maskedA <= 45u);
		EXPECT((masked & 0x00FFFFFFu) == (semi & 0x00FFFFFFu));
		EXPECT(ApplyPinMasksToNetColor(semi, 0xFFFFFFFFu, 0u) == semi);
	}

	// 2. HSV round-trip & wraparound
	{
		for (int deg = 0; deg < 360; deg += 30) {
			const uint32_t c = HSVToABGR(static_cast<float>(deg), 0.85f, 0.90f, 0.75f);
			float h, s, v;
			ABGRToHSV(c, h, s, v);
			float diff = std::fabs(h - static_cast<float>(deg));
			if (diff > 180.0f) diff = 360.0f - diff;
			EXPECT(diff < 2.0f);
			EXPECT(std::fabs(s - 0.85f) < 0.02f);
			EXPECT(std::fabs(v - 0.90f) < 0.02f);
		}
		EXPECT(HSVToABGR(-60.0f, 1.0f, 1.0f, 1.0f) == HSVToABGR(300.0f, 1.0f, 1.0f, 1.0f));
	}

	// 3. Gradient generator modes & edge cases
	{
		NetGradientConfig cfg;
		EXPECT(GenerateNetColorGradient(0, cfg).empty());

		cfg.mode = NetGradientMode::TwoColorRGB;
		cfg.startColor = PackABGR(0, 0, 200, 0xFF);
		cfg.endColor   = PackABGR(200, 100, 0, 0xFF);
		cfg.fillAlpha  = 0.8f;
		cfg.overrideAlpha = true;
		const auto single = GenerateNetColorGradient(1, cfg);
		EXPECT(single.size() == 1);
		EXPECT((single[0] & 0x00FFFFFFu) == (cfg.startColor & 0x00FFFFFFu));
		EXPECT(((single[0] >> 24) & 0xFFu) == 204u);

		const auto rgb3 = GenerateNetColorGradient(3, cfg);
		EXPECT(rgb3.size() == 3);
		EXPECT((rgb3[0] & 0x00FFFFFFu) == (PackABGR(0, 0, 200, 0) & 0x00FFFFFFu));
		EXPECT((rgb3[1] & 0x00FFFFFFu) == (PackABGR(100, 50, 100, 0) & 0x00FFFFFFu));
		EXPECT((rgb3[2] & 0x00FFFFFFu) == (PackABGR(200, 100, 0, 0) & 0x00FFFFFFu));

		// Reverse flips order
		cfg.reverse = true;
		const auto rgb3Rev = GenerateNetColorGradient(3, cfg);
		EXPECT(rgb3Rev.size() == 3 && rgb3Rev[0] == rgb3[2] && rgb3Rev[2] == rgb3[0]);
		cfg.reverse = false;

		// TwoColorHSV short arc vs long arc (Red 0° -> Blue 240°)
		cfg.mode = NetGradientMode::TwoColorHSV;
		cfg.startColor = PackABGR(255, 0, 0, 0xFF);
		cfg.endColor   = PackABGR(0, 0, 255, 0xFF);
		cfg.longHueArc = false;
		const auto shortArc = GenerateNetColorGradient(3, cfg);
		float hMid, sMid, vMid;
		ABGRToHSV(shortArc[1], hMid, sMid, vMid);
		EXPECT(std::fabs(hMid - 300.0f) < 2.0f); // magenta midpoint via short arc

		cfg.longHueArc = true;
		const auto longArc = GenerateNetColorGradient(3, cfg);
		ABGRToHSV(longArc[1], hMid, sMid, vMid);
		EXPECT(std::fabs(hMid - 120.0f) < 2.0f); // green midpoint via long arc

		// Achromatic start (white -> pure green) keeps green hue instead of spinning through red/yellow
		cfg.longHueArc = false;
		cfg.startColor = PackABGR(255, 255, 255, 0xFF);
		cfg.endColor   = PackABGR(0, 255, 0, 0xFF);
		const auto achro = GenerateNetColorGradient(3, cfg);
		ABGRToHSV(achro[1], hMid, sMid, vMid);
		EXPECT(std::fabs(hMid - 120.0f) < 2.0f);

		// Spectrum: evenly spaced distinct colors and first != last (no red-to-red collision)
		cfg.mode = NetGradientMode::Spectrum;
		cfg.startColor = PackABGR(235, 64, 52, 0xFF);
		const auto spec = GenerateNetColorGradient(8, cfg);
		EXPECT(spec.size() == 8);
		EXPECT(spec.front() != spec.back());
		for (size_t i = 0; i < spec.size(); ++i) {
			for (size_t j = i + 1; j < spec.size(); ++j) {
				EXPECT(spec[i] != spec[j]);
			}
		}

		// Presets & quick palette sanity
		const auto &presets = GetNetGradientPresets();
		EXPECT(presets.size() == 6);
		const auto &palette = GetNetQuickPalette();
		EXPECT(palette.size() == 12);
		for (size_t i = 0; i < palette.size(); ++i) {
			EXPECT(palette[i] != 0u);
			for (size_t j = i + 1; j < palette.size(); ++j) EXPECT(palette[i] != palette[j]);
		}
	}

	// 4. SQLite persistence, batch atomicity, no-op sidecar safety, and read-only v14 compatibility
	{
		TempDir tmp("netcolors");
		const std::string boardPath = (tmp.path / "bga_board.brd").u8string();
		const std::string dbPath = BoardState::DatabaseFilename(boardPath);
		std::error_code ec;

		// Remove on nonexistent sidecar must NOT create a database file
		{
			BoardState bs;
			bs.SetFilename(boardPath);
			EXPECT(bs.Load());
			EXPECT(bs.RemoveNetColor("PP1V8_S2"));
			EXPECT(bs.SetNetColorsBatch({{"PP1V8_S2", 0u}, {"PP3V3_S5", 0u}}));
			EXPECT(!filesystem::exists(filesystem::u8path(dbPath), ec));
		}

		const uint32_t colA = PackABGR(235, 60, 60, kDefaultNetColorAlpha);
		const uint32_t colB = PackABGR(60, 200, 235, kDefaultNetColorAlpha);
		const uint32_t colC = PackABGR(120, 230, 80, kDefaultNetColorAlpha);

		// Single set, batch upsert/delete, and empty-name rollback
		{
			BoardState bs;
			bs.SetFilename(boardPath);
			EXPECT(bs.Load());
			EXPECT(bs.SetNetColor("PP1V8_S2", colA));
			EXPECT(bs.netColors.size() == 1 && bs.netColors["PP1V8_S2"] == colA);

			EXPECT(bs.SetNetColorsBatch({{"PP3V3_S5", colB}, {"PP0V9_SOC", colC}, {"PP1V8_S2", 0u}}));
			EXPECT(bs.netColors.size() == 2);
			EXPECT(bs.netColors.count("PP1V8_S2") == 0);
			EXPECT(bs.netColors["PP3V3_S5"] == colB);
			EXPECT(bs.netColors["PP0V9_SOC"] == colC);

			// Invalid empty net name in batch must reject cleanly without modifying state
			EXPECT(!bs.SetNetColorsBatch({{"PP5V_S0", colA}, {"", colB}}));
			EXPECT(bs.netColors.size() == 2);
			EXPECT(bs.Close());
		}

		// Reload and verify persistence
		{
			BoardState bs;
			bs.SetFilename(boardPath);
			EXPECT(bs.Load());
			EXPECT(bs.netColors.size() == 2);
			EXPECT(bs.netColors["PP3V3_S5"] == colB);
			EXPECT(bs.netColors["PP0V9_SOC"] == colC);
			EXPECT(bs.RemoveNetColor("PP3V3_S5"));
			EXPECT(bs.netColors.size() == 1);
			EXPECT(bs.Close());
		}

		{
			BoardState bs;
			bs.SetFilename(boardPath);
			EXPECT(bs.Load());
			EXPECT(bs.netColors.size() == 1);
			EXPECT(bs.netColors["PP0V9_SOC"] == colC);
			EXPECT(bs.Close());
		}

		// Simulate a read-only v14 database (without net_colors table)
#ifndef _WIN32
		{
			const std::string v14Board = (tmp.path / "legacy_v14.brd").u8string();
			const std::string v14Db = BoardState::DatabaseFilename(v14Board);
			{
				BoardState bs;
				bs.SetFilename(v14Board);
				EXPECT(bs.Load());
				EXPECT(bs.SetNetRename("NET1", "ALIAS1"));
				EXPECT(bs.Close());
			}
			sqlite3 *raw = nullptr;
			EXPECT(sqlite3_open(v14Db.c_str(), &raw) == SQLITE_OK);
			EXPECT(sqlite3_exec(raw, "DROP TABLE net_colors; PRAGMA user_version=14;", nullptr, nullptr, nullptr) == SQLITE_OK);
			sqlite3_close(raw);

			EXPECT(chmod(v14Db.c_str(), 0444) == 0);
			{
				BoardState bs;
				bs.SetFilename(v14Board);
				EXPECT(bs.Load());
				EXPECT(bs.IsReadOnly());
				EXPECT(bs.netColors.empty());
				EXPECT(bs.netRenames["NET1"] == "ALIAS1");
				EXPECT(!bs.SetNetColor("NET1", colA));
				EXPECT(bs.netColors.empty());
				EXPECT(bs.Close());
			}
			chmod(v14Db.c_str(), 0644);
		}
#endif
	}
}

void TestBoardOutlineResize() {
	using Bounds = BoardState::BoardOutlineBounds;

	// 1. Validation
	{
		Bounds empty;
		EXPECT(!empty.IsValid());

		Bounds badWidth{true, 100.f, 0.f, 100.f, 500.f};
		EXPECT(!badWidth.IsValid());

		Bounds badHeight{true, 0.f, 500.f, 100.f, 400.f};
		EXPECT(!badHeight.IsValid());

		Bounds nanBounds{true, 0.f, 0.f, std::numeric_limits<float>::quiet_NaN(), 500.f};
		EXPECT(!nanBounds.IsValid());

		Bounds ok{true, 0.f, 0.f, 2000.f, 1500.f};
		EXPECT(ok.IsValid());
		EXPECT(std::fabs(ok.Width() - 2000.f) < 1e-4f);
		EXPECT(std::fabs(ok.Height() - 1500.f) < 1e-4f);
	}

	// 2. Anchored resize across all 9 anchors
	{
		const Bounds base{true, 100.f, 200.f, 1100.f, 700.f}; // 1000 x 500
		const float newW = 1400.f, newH = 700.f;

		// Top-Left (-1, +1): minX=100 fixed, maxY=700 fixed
		const auto tl = Bounds::Anchored(base, newW, newH, -1, 1);
		EXPECT(tl.IsValid() && tl.minX == 100.f && tl.maxX == 1500.f && tl.minY == 0.f && tl.maxY == 700.f);

		// Top (0, +1): center X=600 fixed, maxY=700 fixed
		const auto top = Bounds::Anchored(base, newW, newH, 0, 1);
		EXPECT(top.IsValid() && top.minX == -100.f && top.maxX == 1300.f && top.minY == 0.f && top.maxY == 700.f);

		// Top-Right (+1, +1): maxX=1100 fixed, maxY=700 fixed
		const auto tr = Bounds::Anchored(base, newW, newH, 1, 1);
		EXPECT(tr.IsValid() && tr.minX == -300.f && tr.maxX == 1100.f && tr.minY == 0.f && tr.maxY == 700.f);

		// Left (-1, 0): minX=100 fixed, center Y=450 fixed
		const auto left = Bounds::Anchored(base, newW, newH, -1, 0);
		EXPECT(left.IsValid() && left.minX == 100.f && left.maxX == 1500.f && left.minY == 100.f && left.maxY == 800.f);

		// Center (0, 0)
		const auto center = Bounds::Anchored(base, newW, newH, 0, 0);
		EXPECT(center.IsValid() && center.minX == -100.f && center.maxX == 1300.f && center.minY == 100.f && center.maxY == 800.f);

		// Right (+1, 0)
		const auto right = Bounds::Anchored(base, newW, newH, 1, 0);
		EXPECT(right.IsValid() && right.minX == -300.f && right.maxX == 1100.f && right.minY == 100.f && right.maxY == 800.f);

		// Bottom-Left (-1, -1)
		const auto bl = Bounds::Anchored(base, newW, newH, -1, -1);
		EXPECT(bl.IsValid() && bl.minX == 100.f && bl.maxX == 1500.f && bl.minY == 200.f && bl.maxY == 900.f);

		// Bottom (0, -1)
		const auto bottom = Bounds::Anchored(base, newW, newH, 0, -1);
		EXPECT(bottom.IsValid() && bottom.minX == -100.f && bottom.maxX == 1300.f && bottom.minY == 200.f && bottom.maxY == 900.f);

		// Bottom-Right (+1, -1)
		const auto br = Bounds::Anchored(base, newW, newH, 1, -1);
		EXPECT(br.IsValid() && br.minX == -300.f && br.maxX == 1100.f && br.minY == 200.f && br.maxY == 900.f);

		// Non-positive dimensions rejected
		EXPECT(!Bounds::Anchored(base, 0.f, 500.f, 0, 0).IsValid());
		EXPECT(!Bounds::Anchored(base, 500.f, -10.f, 0, 0).IsValid());
	}

	// 3. Edge-adjusted bounds
	{
		const Bounds base{true, 0.f, 0.f, 1000.f, 800.f};
		const auto expanded = Bounds::EdgeAdjusted(base, 100.f, 250.f, 50.f, 150.f);
		EXPECT(expanded.IsValid());
		EXPECT(expanded.minX == -100.f && expanded.maxX == 1250.f);
		EXPECT(expanded.minY == -50.f && expanded.maxY == 950.f);

		const auto trimmed = Bounds::EdgeAdjusted(base, -100.f, -200.f, -50.f, -150.f);
		EXPECT(trimmed.IsValid());
		EXPECT(trimmed.minX == 100.f && trimmed.maxX == 800.f);
		EXPECT(trimmed.minY == 50.f && trimmed.maxY == 650.f);

		// Over-trimming past opposite edge is rejected
		EXPECT(!Bounds::EdgeAdjusted(base, -600.f, -400.f, 0.f, 0.f).IsValid());
		EXPECT(!Bounds::EdgeAdjusted(base, 0.f, 0.f, -500.f, -400.f).IsValid());
	}

	// 4. Outline point mapping & round-trip
	{
		const Bounds orig{true, 0.f, 0.f, 2000.f, 1000.f};
		const Bounds resized{true, -500.f, 100.f, 2500.f, 1600.f}; // 3000 x 1500
		const auto corner0 = orig.MapPoint(0.f, 0.f, resized);
		EXPECT(std::fabs(corner0.first - (-500.f)) < 1e-4f && std::fabs(corner0.second - 100.f) < 1e-4f);
		const auto corner1 = orig.MapPoint(2000.f, 1000.f, resized);
		EXPECT(std::fabs(corner1.first - 2500.f) < 1e-4f && std::fabs(corner1.second - 1600.f) < 1e-4f);
		// Interior notch vertex at (500, 250) -> (25%, 25%) -> (-500 + 750, 100 + 375) = (250, 475)
		const auto notch = orig.MapPoint(500.f, 250.f, resized);
		EXPECT(std::fabs(notch.first - 250.f) < 1e-4f && std::fabs(notch.second - 475.f) < 1e-4f);
		// Round-trip back to original
		const auto back = resized.MapPoint(notch.first, notch.second, orig);
		EXPECT(std::fabs(back.first - 500.f) < 1e-4f && std::fabs(back.second - 250.f) < 1e-4f);
	}

	// 5. SQLite persistence, no-op sidecar safety, migration from v15, and read-only v15 compatibility
	{
		TempDir tmp("boardresize");
		const std::string boardPath = (tmp.path / "resized.bvr").u8string();
		const std::string dbPath = BoardState::DatabaseFilename(boardPath);
		std::error_code ec;

		// Clearing on nonexistent sidecar must NOT create a database file
		{
			BoardState bs;
			bs.SetFilename(boardPath);
			EXPECT(bs.Load());
			EXPECT(!bs.boardOutlineBounds.valid);
			EXPECT(bs.ClearBoardOutlineBounds());
			EXPECT(!filesystem::exists(filesystem::u8path(dbPath), ec));
		}

		// Save, reload, update, clear, reload
		const Bounds first{true, -250.f, 0.f, 2750.f, 1800.f};
		const Bounds second{true, 0.f, -100.f, 3200.f, 2100.f};
		{
			BoardState bs;
			bs.SetFilename(boardPath);
			EXPECT(bs.Load());
			EXPECT(!bs.SetBoardOutlineBounds(Bounds{true, 100.f, 0.f, 100.f, 500.f}));
			EXPECT(bs.SetBoardOutlineBounds(first));
			EXPECT(bs.boardOutlineBounds == first);
			EXPECT(bs.Close());
		}
		{
			BoardState bs;
			bs.SetFilename(boardPath);
			EXPECT(bs.Load());
			EXPECT(bs.boardOutlineBounds.IsValid());
			EXPECT(bs.boardOutlineBounds == first);
			EXPECT(bs.SetBoardOutlineBounds(second));
			EXPECT(bs.Close());
		}
		{
			BoardState bs;
			bs.SetFilename(boardPath);
			EXPECT(bs.Load());
			EXPECT(bs.boardOutlineBounds == second);
			EXPECT(bs.ClearBoardOutlineBounds());
			EXPECT(!bs.boardOutlineBounds.valid);
			EXPECT(bs.Close());
		}
		{
			BoardState bs;
			bs.SetFilename(boardPath);
			EXPECT(bs.Load());
			EXPECT(!bs.boardOutlineBounds.valid);
			EXPECT(bs.Close());
		}

#ifndef _WIN32
		// Simulate a read-only v15 database (without board_outline_bounds): load succeeds & blocks writes.
		{
			const std::string v15RoBoard = (tmp.path / "legacy_v15_ro.bvr").u8string();
			const std::string v15RoDb = BoardState::DatabaseFilename(v15RoBoard);
			{
				BoardState bs;
				bs.SetFilename(v15RoBoard);
				EXPECT(bs.Load());
				EXPECT(bs.SetNetRename("N1", "VCC_3V3"));
				EXPECT(bs.Close());
			}
			sqlite3 *raw = nullptr;
			EXPECT(sqlite3_open(v15RoDb.c_str(), &raw) == SQLITE_OK);
			EXPECT(sqlite3_exec(raw, "DROP TABLE board_outline_bounds; PRAGMA user_version=15;", nullptr, nullptr, nullptr) == SQLITE_OK);
			sqlite3_close(raw);

			EXPECT(chmod(v15RoDb.c_str(), 0444) == 0);
			{
				BoardState bs;
				bs.SetFilename(v15RoBoard);
				EXPECT(bs.Load());
				EXPECT(bs.IsReadOnly());
				EXPECT(!bs.boardOutlineBounds.valid);
				EXPECT(bs.netRenames["N1"] == "VCC_3V3");
				EXPECT(!bs.SetBoardOutlineBounds(first));
				EXPECT(!bs.ClearBoardOutlineBounds());
				EXPECT(bs.Close());
			}
			chmod(v15RoDb.c_str(), 0644);
		}
#endif
		// Simulate a writable v15 database: load migrates to v16 and saves cleanly.
		{
			const std::string v15RwBoard = (tmp.path / "legacy_v15_rw.bvr").u8string();
			const std::string v15RwDb = BoardState::DatabaseFilename(v15RwBoard);
			{
				BoardState bs;
				bs.SetFilename(v15RwBoard);
				EXPECT(bs.Load());
				EXPECT(bs.SetNetRename("N1", "VCC_3V3"));
				EXPECT(bs.Close());
			}
			sqlite3 *raw = nullptr;
			EXPECT(sqlite3_open(v15RwDb.c_str(), &raw) == SQLITE_OK);
			EXPECT(sqlite3_exec(raw, "DROP TABLE board_outline_bounds; PRAGMA user_version=15;", nullptr, nullptr, nullptr) == SQLITE_OK);
			sqlite3_close(raw);

			{
				BoardState bs;
				bs.SetFilename(v15RwBoard);
				EXPECT(bs.Load());
				EXPECT(!bs.IsReadOnly());
				EXPECT(QueryInt(bs.Database(), "PRAGMA user_version;") == 16);
				EXPECT(bs.SetBoardOutlineBounds(first));
				EXPECT(bs.Close());
			}
			{
				BoardState bs;
				bs.SetFilename(v15RwBoard);
				EXPECT(bs.Load());
				EXPECT(bs.boardOutlineBounds == first);
				EXPECT(bs.Close());
			}
		}
	}
}

void TestComponentSnapping() {
	using namespace ComponentSnap;
	const auto makeBox = [](float cx, float cy, float w, float h, size_t id) {
		return Box{cx - w * 0.5f, cy - h * 0.5f, cx + w * 0.5f, cy + h * 0.5f, cx, cy, id};
	};
	const auto shiftBox = [](const Box &b, float targetX, float targetY) {
		const float dx = targetX - b.centerX;
		const float dy = targetY - b.centerY;
		return Box{b.minX + dx, b.minY + dy, b.maxX + dx, b.maxY + dy, targetX, targetY, b.id};
	};

	// 1. Two identical 0402 resistors in an '=' shape -> 3 simultaneous vertical snap lines (left, center, right).
	{
		Params p;
		p.viewport = {-200.f, -200.f, 400.f, 400.f};
		p.scale = 2.5f;
		p.moveAxis = 1; // X drag

		const Box topR = makeBox(100.f, 100.f, 40.f, 20.f, 0);
		const Box moving = makeBox(101.5f, 140.f, 40.f, 20.f, 1); // gap = 20 mils, offset X = 1.5 mils (< 3.2 mils)
		const std::vector<Box> neighbors = {topR};

		const auto res = SolveBodySnaps(moving, neighbors, p);
		EXPECT(res.snapped[0]);
		EXPECT(!res.snapped[1]);
		EXPECT(std::fabs(res.targetX - 100.f) < 1e-3f);

		const Box snapped = shiftBox(moving, res.targetX, res.targetY);
		const auto guides = CollectAlignmentGuides(snapped, neighbors, p, res.snapped);
		EXPECT(guides.size() == 3);
		int edgeCount = 0, centerCount = 0;
		bool sawLeft = false, sawCenter = false, sawRight = false;
		for (const auto &g : guides) {
			EXPECT(g.axis == 0);
			if (g.kind == GuideKind::Edge) {
				++edgeCount;
				if (std::fabs(g.coord - 80.f) < 1e-2f) sawLeft = true;
				if (std::fabs(g.coord - 120.f) < 1e-2f) sawRight = true;
				// Edge guide should span outer edge to outer edge (topR minY=90 to moving maxY=150).
				EXPECT(std::fabs(g.spanMin - 90.f) < 1e-2f);
				EXPECT(std::fabs(g.spanMax - 150.f) < 1e-2f);
			} else {
				++centerCount;
				if (std::fabs(g.coord - 100.f) < 1e-2f) sawCenter = true;
				EXPECT(std::fabs(g.spanMin - 100.f) < 1e-2f);
				EXPECT(std::fabs(g.spanMax - 140.f) < 1e-2f);
			}
		}
		EXPECT(edgeCount == 2);
		EXPECT(centerCount == 1);
		EXPECT(sawLeft && sawCenter && sawRight);
	}

	// 2. Dense 0402 capacitor forest: distant rows (> 50 mils away) are ignored, and collinear neighbors merge.
	{
		Params p;
		p.viewport = {-200.f, -200.f, 500.f, 500.f};
		p.scale = 2.5f;
		p.moveAxis = 1;

		const Box moving = makeBox(100.f, 200.f, 40.f, 20.f, 99);
		const Box nearAbove = makeBox(100.f, 160.f, 40.f, 20.f, 0);   // edge gap = 20 mils (eligible)
		const Box nearAbove2 = makeBox(100.f, 135.f, 40.f, 20.f, 1);  // edge gap = 45 mils (eligible, collinear)
		const Box farRow = makeBox(101.f, 100.f, 40.f, 20.f, 2);      // edge gap = 80 mils (> 50 mils -> excluded!)
		const Box offscreen = makeBox(100.5f, 1000.f, 40.f, 20.f, 3); // offscreen -> excluded!
		const std::vector<Box> neighbors = {nearAbove, nearAbove2, farRow, offscreen};

		EXPECT(IsNeighborEligible(moving, nearAbove, 0, p));
		EXPECT(IsNeighborEligible(moving, nearAbove2, 0, p));
		EXPECT(!IsNeighborEligible(moving, farRow, 0, p));
		EXPECT(!IsNeighborEligible(moving, offscreen, 0, p));

		const auto guides = CollectAlignmentGuides(moving, neighbors, p, {true, false});
		// Collinear neighbors merge into 3 unique guides (left, center, right) instead of 6.
		EXPECT(guides.size() == 3);
		for (const auto &g : guides) {
			// Spans should stop at the nearest aligned neighbor above (nearAbove), not shoot to nearAbove2.
			if (g.kind == GuideKind::Center) EXPECT(std::fabs(g.spanMin - 160.f) < 1e-2f);
			else EXPECT(std::fabs(g.spanMin - 150.f) < 1e-2f);
		}
	}

	// 3. XSS APU + two FBGA GDDR6 chips ("triforce") + decoupling cap clutter.
	{
		Params p;
		p.viewport = {-500.f, -500.f, 2500.f, 2500.f};
		p.scale = 0.4f; // zoomed out to view the full APU + GDDR6 triforce
		p.moveAxis = 0; // free 2D move

		// Large XSS APU centered at (1000, 500), size 860x860 mils (X: 570..1430, Y: 70..930).
		const Box apu = makeBox(1000.f, 500.f, 860.f, 860.f, 0);
		// Right GDDR6 at (1500, 1500), size 470x550 mils (X: 1265..1735, Y: 1225..1775).
		const Box gddrRight = makeBox(1500.f, 1500.f, 470.f, 550.f, 1);
		// Tiny 0402 decoupling cap near Left GDDR6's target that would otherwise hijack snap if not suppressed.
		const Box tinyCap = makeBox(808.f, 1180.f, 40.f, 20.f, 2);

		// Moving Left GDDR6 (470x550) dragged near X left-edge == APU left-edge (570 -> centerX = 805)
		// and Y aligned with Right GDDR6 (centerY = 1500).
		// Vertical gap to APU = 1225 - 930 = 295 mils (> old 100-mil limit!).
		// Horizontal gap to Right GDDR6 = 1265 - 1040 = 225 mils (or even 600 mils!).
		const Box gddrLeft = makeBox(812.f, 1508.f, 470.f, 550.f, 3);
		const std::vector<Box> neighbors = {apu, gddrRight, tinyCap};

		EXPECT(IsNeighborEligible(gddrLeft, apu, 0, p));
		EXPECT(IsNeighborEligible(gddrLeft, gddrRight, 1, p));
		EXPECT(!IsNeighborEligible(gddrLeft, tinyCap, 0, p)); // tiny clutter suppressed while zoomed out

		const auto res = SolveBodySnaps(gddrLeft, neighbors, p);
		EXPECT(res.snapped[0]);
		EXPECT(res.snapped[1]);
		EXPECT(std::fabs(res.targetX - 805.f) < 1e-2f);  // left edge snapped to APU left edge (570)
		EXPECT(std::fabs(res.targetY - 1500.f) < 1e-2f); // snapped to Right GDDR6 Y

		const Box snapped = shiftBox(gddrLeft, res.targetX, res.targetY);
		const auto guides = CollectAlignmentGuides(snapped, neighbors, p, res.snapped);
		// Expect 1 vertical edge line to APU + 3 horizontal lines (top, center, bottom) to Right GDDR6 = 4 total!
		EXPECT(guides.size() == 4);
		int xGuides = 0, yGuides = 0;
		for (const auto &g : guides) {
			if (g.axis == 0) ++xGuides;
			else ++yGuides;
		}
		EXPECT(xGuides == 1);
		EXPECT(yGuides == 3);

		// When zoomed way in on the GDDR6 corner, the 0402 cap becomes visually large enough to snap if desired.
		Params zoomedIn = p;
		zoomedIn.scale = 2.0f;
		EXPECT(IsNeighborEligible(makeBox(808.f, 1215.f, 470.f, 550.f, 3), tinyCap, 0, zoomedIn));
	}

	// 4. Equal spacing works for real separated gaps and ignores overlapping-interval pairs.
	{
		Params p;
		p.viewport = {-200.f, -200.f, 600.f, 600.f};
		p.scale = 2.0f;
		p.moveAxis = 1;

		const Box c1 = makeBox(100.f, 100.f, 40.f, 20.f, 0); // X: 80..120
		const Box c2 = makeBox(160.f, 100.f, 40.f, 20.f, 1); // X: 140..180 (gap = 20)
		const Box moving = makeBox(221.f, 100.f, 40.f, 20.f, 2); // target 'after' = 220 (gap = 20)
		const auto res = SolveBodySnaps(moving, {c1, c2}, p);
		EXPECT(res.snapped[0]);
		EXPECT(res.hasSpacing[0]);
		EXPECT(std::fabs(res.targetX - 220.f) < 1e-2f);

		// Overlapping X neighbors (stacked vertically with 2-mil X jitter) must not create bogus spacing snaps.
		const Box s1 = makeBox(100.f, 80.f, 40.f, 20.f, 0);
		const Box s2 = makeBox(102.f, 120.f, 40.f, 20.f, 1);
		const Box farMoving = makeBox(150.f, 100.f, 40.f, 20.f, 2);
		const auto badRes = SolveBodySnaps(farMoving, {s1, s2}, p);
		EXPECT(!badRes.hasSpacing[0]);
	}
}

void TestFineTuneViewTransformAndHitTest() {
	using namespace FineTune;
	const Rect body{100.f, 200.f, 200.f, 260.f}; // 100x60 mils, center (150, 230)
	const std::vector<PinItem> pins = {
	    {"1", "1", 110.f, 250.f, 10.f}, // top-left in board space (higher Y, lower X)
	    {"2", "2", 190.f, 210.f, 10.f}, // bottom-right in board space (lower Y, higher X)
	};

	// 1. Exact round-trip BoardToScreen <-> ScreenToBoard and ScreenDeltaToBoardDelta across all 8 side x rotation combos.
	for (int side = 0; side <= 1; ++side) {
		for (int rot = 0; rot < 4; ++rot) {
			const ViewTransform vt = ViewTransform::Fit(
			    body, pins, {40.f, 80.f}, {420.f, 420.f}, side, rot, 1.5f, {12.f, -7.f});
			for (const Vec2 pt : {Vec2{110.f, 250.f}, Vec2{190.f, 210.f}, Vec2{150.f, 230.f}}) {
				const Vec2 sp = vt.BoardToScreen(pt);
				const Vec2 rt = vt.ScreenToBoard(sp);
				EXPECT(std::fabs(rt.x - pt.x) < 1e-3f);
				EXPECT(std::fabs(rt.y - pt.y) < 1e-3f);
			}
			const Vec2 s0{200.f, 250.f};
			const Vec2 ds{37.f, -23.f};
			const Vec2 b0 = vt.ScreenToBoard(s0);
			const Vec2 b1 = vt.ScreenToBoard({s0.x + ds.x, s0.y + ds.y});
			const Vec2 db = vt.ScreenDeltaToBoardDelta(ds);
			EXPECT(std::fabs((b1.x - b0.x) - db.x) < 1e-3f);
			EXPECT(std::fabs((b1.y - b0.y) - db.y) < 1e-3f);
		}
	}

	// 2. Verify Y-up board orientation (matching BoardView::CoordToScreen) and bottom-side X mirror.
	{
		const ViewTransform top0 = ViewTransform::Fit(body, pins, {0.f, 0.f}, {400.f, 400.f}, 0, 0);
		const Vec2 p1s = top0.BoardToScreen({110.f, 250.f});
		const Vec2 p2s = top0.BoardToScreen({190.f, 210.f});
		EXPECT(p1s.x < p2s.x); // lower board X -> further left on top side
		EXPECT(p1s.y < p2s.y); // higher board Y -> further UP (smaller screen Y)

		const ViewTransform bot0 = ViewTransform::Fit(body, pins, {0.f, 0.f}, {400.f, 400.f}, 1, 0);
		const Vec2 bp1 = bot0.BoardToScreen({110.f, 250.f});
		const Vec2 bp2 = bot0.BoardToScreen({190.f, 210.f});
		EXPECT(bp1.x > bp2.x); // mirrored X on bottom side
		EXPECT(bp1.y < bp2.y); // Y still points up!

		// 90 deg CW: CoordToScreen returns (-ty, tx) -> board +Y points right, board +X points down.
		const ViewTransform top1 = ViewTransform::Fit(body, pins, {0.f, 0.f}, {400.f, 400.f}, 0, 1);
		const Vec2 dirR = top1.ScreenAxisToBoardDir(true);
		const Vec2 dirD = top1.ScreenAxisToBoardDir(false);
		EXPECT(std::fabs(dirR.x) < 1e-5f && std::fabs(dirR.y - 1.f) < 1e-5f);
		EXPECT(std::fabs(dirD.x - 1.f) < 1e-5f && std::fabs(dirD.y) < 1e-5f);
	}

	// 3. ViewTransform::Fit includes out-of-body pins and ZoomAt keeps cursor board point invariant.
	{
		std::vector<PinItem> widePins = pins;
		widePins.push_back({"3", "3", 450.f, 230.f, 15.f});
		const ViewTransform fit = ViewTransform::Fit(body, widePins, {10.f, 20.f}, {400.f, 400.f}, 0, 0);
		const Vec2 p3s = fit.BoardToScreen({450.f, 230.f});
		EXPECT(p3s.x >= 10.f && p3s.x <= 410.f);
		EXPECT(p3s.y >= 20.f && p3s.y <= 420.f);

		float zoom = 1.f;
		Vec2 pan{0.f, 0.f};
		const Vec2 cursor{310.f, 145.f};
		const Vec2 boardBefore = fit.ScreenToBoard(cursor);
		ViewTransform::ZoomAt(fit, cursor, 3.0f, zoom, pan);
		EXPECT(std::fabs(zoom - 3.0f) < 1e-4f);
		const ViewTransform zoomed = ViewTransform::Fit(body, widePins, {10.f, 20.f}, {400.f, 400.f}, 0, 0, zoom, pan);
		const Vec2 boardAfter = zoomed.ScreenToBoard(cursor);
		EXPECT(std::fabs(boardAfter.x - boardBefore.x) < 1e-2f);
		EXPECT(std::fabs(boardAfter.y - boardBefore.y) < 1e-2f);
	}

	// 4. HitTestPin picks closest overlapping pin and uses true pad radius; PinsInScreenRect ignores corner order.
	{
		const std::vector<PinItem> overlapping = {
		    {"1", "1", 145.f, 230.f, 10.f},
		    {"2", "2", 155.f, 230.f, 10.f},
		};
		const ViewTransform vt = ViewTransform::Fit(body, overlapping, {0.f, 0.f}, {400.f, 400.f}, 0, 0);
		const Vec2 s1 = vt.BoardToScreen({145.f, 230.f});
		const Vec2 s2 = vt.BoardToScreen({155.f, 230.f});
		// Point inside both pads' circles, slightly closer to pin 1 -> must return 0 (not last-in-list 1!).
		const Vec2 near1{s1.x + (s2.x - s1.x) * 0.3f, s1.y};
		EXPECT(HitTestPin(overlapping, vt, near1, 4.f) == 0);
		// Point at 0.8 * true radius from pin 1 (outside 0.5*radius!) must still hit pin 1.
		const Vec2 outerEdge{s1.x - 10.f * vt.scale * 0.8f, s1.y};
		EXPECT(HitTestPin(overlapping, vt, outerEdge, 3.f) == 0);
		// Point far away misses.
		EXPECT(HitTestPin(overlapping, vt, {5.f, 5.f}, 4.f) == -1);

		const auto boxHits = PinsInScreenRect(overlapping, vt, {s2.x + 5.f, s2.y + 5.f}, {s1.x - 5.f, s1.y - 5.f});
		EXPECT(boxHits.size() == 2);
	}
}

void TestFineTuneDragSnap() {
	using namespace FineTune;
	const std::vector<PinItem> startPins = {
	    {"1", "1", 10.f, 20.f, 5.f}, // anchor (moving)
	    {"2", "2", 12.f, 20.f, 5.f}, // also moving in multi-select (must NOT snap to self!)
	    {"3", "3", 30.f, 20.f, 5.f}, // stationary
	    {"4", "4", 29.f, 45.f, 5.f}, // stationary, closer X to candidate 28.5 than pin 3!
	};
	const Vec2 bodyCenter{50.f, 50.f};

	// 1. Multi-pin drag ignores moving siblings and snaps to the CLOSEST stationary target (pin 4 at x=29, not pin 3 at x=30).
	{
		const std::vector<bool> moving{true, true, false, false};
		// Anchor starts at (10, 20); raw delta (+18.5, +24.2) -> candidate (28.5, 44.2).
		const auto res = SolveDragSnap(startPins, moving, 0, {18.5f, 24.2f}, bodyCenter,
		                               3.f, true, true, true, false);
		EXPECT(res.snappedX && !res.guideX.isSymmetry);
		EXPECT(std::fabs(res.guideX.coord - 29.f) < 1e-4f);
		EXPECT(std::fabs(res.delta.x - 19.f) < 1e-4f);
		EXPECT(res.snappedY && !res.guideY.isSymmetry);
		EXPECT(std::fabs(res.guideY.coord - 45.f) < 1e-4f);
		EXPECT(std::fabs(res.delta.y - 25.f) < 1e-4f);

		// Moving anchor by (+1.5, 0) puts candidate at x=11.5 (0.5 from moving sibling pin 2 at x=12):
		// must NOT snap to pin 2 because pin 2 is also in `moving`!
		const auto noSelfSnap = SolveDragSnap(startPins, moving, 0, {1.5f, 0.f}, bodyCenter,
		                                      3.f, true, false, false, false);
		EXPECT(!noSelfSnap.snappedX);
		EXPECT(std::fabs(noSelfSnap.delta.x - 1.5f) < 1e-4f);
	}

	// 2. Symmetry centerline snapping + Alt bypass + Shift axis lock.
	{
		const std::vector<bool> moving{true, false, false, false};
		// Candidate (49.2, 51.0) is within 3 mils of bodyCenter (50, 50).
		const auto sym = SolveDragSnap(startPins, moving, 0, {39.2f, 31.0f}, bodyCenter,
		                               3.f, true, true, true, false);
		EXPECT(sym.snappedX && sym.guideX.isSymmetry && std::fabs(sym.guideX.coord - 50.f) < 1e-4f);
		EXPECT(sym.snappedY && sym.guideY.isSymmetry && std::fabs(sym.guideY.coord - 50.f) < 1e-4f);

		// Disabled snapping (Alt held).
		const auto noSnap = SolveDragSnap(startPins, moving, 0, {39.2f, 31.0f}, bodyCenter,
		                                  3.f, false, true, true, false);
		EXPECT(!noSnap.snappedX && !noSnap.snappedY);
		EXPECT(std::fabs(noSnap.delta.x - 39.2f) < 1e-4f);
		EXPECT(std::fabs(noSnap.delta.y - 31.0f) < 1e-4f);

		// Axis lock (Shift held): horizontal dominant -> dy forced to 0 and Y does NOT snap.
		const auto locked = SolveDragSnap(startPins, moving, 0, {39.2f, 24.5f}, bodyCenter,
		                                  3.f, true, true, true, true);
		EXPECT(locked.snappedX && std::fabs(locked.delta.x - 40.f) < 1e-4f);
		EXPECT(!locked.snappedY && std::fabs(locked.delta.y) < 1e-6f);
	}
}

void TestFineTunePinOperationsAndGrid() {
	using namespace FineTune;

	// 1. Diameter <-> Radius mm conversion.
	EXPECT(std::fabs(RadiusToDiameterMm(10.f) - 0.508f) < 1e-4f);
	EXPECT(std::fabs(DiameterMmToRadiusMils(0.45f) - (0.45f / 0.0254f * 0.5f)) < 1e-3f);
	EXPECT(DiameterMmToRadiusMils(std::numeric_limits<float>::quiet_NaN()) == kMinPadRadiusMils);

	// 2. AlignPins respects board side & rotation.
	{
		std::vector<PinItem> pins = {{"1", "1", 10.f, 20.f, 5.f}, {"2", "2", 40.f, 80.f, 5.f}};
		// Top side rot 0: visual Top = max board Y (80).
		EXPECT(AlignPins(pins, {0, 1}, AlignMode::Top, 0, 0));
		EXPECT(std::fabs(pins[0].y - 80.f) < 1e-4f && std::fabs(pins[1].y - 80.f) < 1e-4f);
		// Bottom side rot 0: visual Left = max board X (40) because X is mirrored!
		EXPECT(AlignPins(pins, {0, 1}, AlignMode::Left, 1, 0));
		EXPECT(std::fabs(pins[0].x - 40.f) < 1e-4f && std::fabs(pins[1].x - 40.f) < 1e-4f);
		// Top side rot 1 (90 deg CW): board +Y points right, board +X points down -> visual Top = min board X!
		pins = {{"1", "1", 15.f, 20.f, 5.f}, {"2", "2", 45.f, 80.f, 5.f}};
		EXPECT(AlignPins(pins, {0, 1}, AlignMode::Top, 0, 1));
		EXPECT(std::fabs(pins[0].x - 15.f) < 1e-4f && std::fabs(pins[1].x - 15.f) < 1e-4f);
		// Single pin -> no-op.
		EXPECT(!AlignPins(pins, {0}, AlignMode::Left, 0, 0));
	}

	// 3. DistributePins keeps endpoints fixed and spaces intermediate pins evenly.
	{
		std::vector<PinItem> pins = {
		    {"1", "1", 10.f, 50.f, 5.f},
		    {"2", "2", 18.f, 50.f, 5.f},
		    {"3", "3", 22.f, 50.f, 5.f},
		    {"4", "4", 100.f, 50.f, 5.f},
		};
		EXPECT(DistributePins(pins, {0, 1, 2, 3}));
		EXPECT(std::fabs(pins[0].x - 10.f) < 1e-4f);
		EXPECT(std::fabs(pins[1].x - 40.f) < 1e-4f);
		EXPECT(std::fabs(pins[2].x - 70.f) < 1e-4f);
		EXPECT(std::fabs(pins[3].x - 100.f) < 1e-4f);
	}

	// 4. RespacePins: wall-crush regression test! Pins clustered near right edge keep exact equal pitch inside body.
	{
		const Rect body{0.f, 0.f, 100.f, 40.f};
		std::vector<PinItem> pins = {
		    {"1", "1", 70.f, 10.f, 5.f},
		    {"2", "2", 80.f, 14.f, 5.f},
		    {"3", "3", 90.f, 18.f, 5.f},
		    {"4", "4", 95.f, 22.f, 5.f},
		};
		EXPECT(RespacePins(pins, {0, 1, 2, 3}, body, 20.f, RespaceAxis::Auto));
		// Span is 3 * 20 = 60, group center clamped to maxCenter = 100 - 30 = 70 -> pins at 40, 60, 80, 100!
		EXPECT(std::fabs(pins[0].x - 40.f) < 1e-4f);
		EXPECT(std::fabs(pins[1].x - 60.f) < 1e-4f);
		EXPECT(std::fabs(pins[2].x - 80.f) < 1e-4f);
		EXPECT(std::fabs(pins[3].x - 100.f) < 1e-4f);
		// Every consecutive spacing is strictly 20.0 mils (no wall crushing!).
		for (size_t i = 0; i + 1 < pins.size(); ++i) {
			EXPECT(std::fabs((pins[i + 1].x - pins[i].x) - 20.f) < 1e-4f);
		}
		// Secondary coordinate aligned to average (16.0).
		for (const auto &p : pins) EXPECT(std::fabs(p.y - 16.f) < 1e-4f);
	}

	// 5. SnapPinsToEdges: clamps excessive padding to half body size instead of overshooting past center.
	{
		const Rect body{0.f, 0.f, 40.f, 20.f};
		std::vector<PinItem> pins = {
		    {"1", "1", 3.f, 10.f, 5.f},  // closest to left edge
		    {"2", "2", 20.f, 18.f, 5.f}, // closest to top edge (maxY = 20)
		};
		EXPECT(SnapPinsToEdges(pins, {0, 1}, body, 5.f));
		EXPECT(std::fabs(pins[0].x - 5.f) < 1e-4f);
		EXPECT(std::fabs(pins[1].y - 15.f) < 1e-4f);

		// Padding larger than body dimensions clamps at body center (20, 10), never crosses opposite edge!
		pins[0] = {"1", "1", 2.f, 10.f, 5.f};
		pins[1] = {"2", "2", 20.f, 19.f, 5.f};
		EXPECT(SnapPinsToEdges(pins, {0, 1}, body, 100.f));
		EXPECT(std::fabs(pins[0].x - 20.f) < 1e-4f);
		EXPECT(std::fabs(pins[1].y - 10.f) < 1e-4f);
	}

	// 6. GenerateGridPins: Y-up top-to-bottom ordering, bottom-side X mirror, collision-free numbering, safety caps.
	{
		const Rect body{0.f, 0.f, 100.f, 60.f}; // center (50, 30)
		GridParams gp;
		gp.rows = 2;
		gp.cols = 3;
		gp.pitchMils = 20.f;
		gp.paddingMils = 5.f;
		gp.padDiameterMils = 16.f; // stored radius = 8.f
		gp.side = 0;

		std::vector<PinItem> out;
		// Existing pins include alphanumeric "1A", "A1", and integer "5": next number must be "6" (not "2").
		EXPECT(GenerateGridPins(body, gp, {"1A", "A1", "5"}, false, out) == nullptr);
		EXPECT(out.size() == 6);
		EXPECT(out[0].originalNumber == "6" && out[5].originalNumber == "11");
		EXPECT(std::fabs(out[0].radius - 8.f) < 1e-4f);
		// Row 0 is visual top (higher Y than Row 1); Col 0 is visual left (lower X than Col 2 on Top side).
		EXPECT(out[0].y > out[3].y);
		EXPECT(out[0].x < out[1].x && out[1].x < out[2].x);

		// Bottom side: Col 0 is visual left -> HIGHER board X than Col 2; Row 0 still higher board Y.
		gp.side = 1;
		EXPECT(GenerateGridPins(body, gp, {"5"}, true, out) == nullptr);
		EXPECT(out[0].originalNumber == "1" && out[5].originalNumber == "6");
		EXPECT(out[0].y > out[3].y);
		EXPECT(out[0].x > out[1].x && out[1].x > out[2].x);

		// Excessive pin count (> 4096) rejected cleanly.
		gp.rows = 100;
		gp.cols = 100;
		EXPECT(GenerateGridPins(body, gp, {}, true, out) != nullptr);
		EXPECT(out.empty());
	}
}

void TestBoardStateReplaceUserComponentPins() {
	TempDir tmp("replace_user_pins");
	const std::string boardPath = (tmp.path / "board.brd").u8string();
	{
		BoardState bs;
		bs.SetFilename(boardPath);
		EXPECT(bs.Load());
		BoardState::UserComponent u1{"U1", 10.f, 20.f, 80.f, 40.f, 0, ""};
		BoardState::UserComponent u2{"U2", 200.f, 200.f, 40.f, 40.f, 1, ""};
		EXPECT(bs.CreateUserComponent(u1, {{"U1", "1", 5.f, 10.f, 8.f}, {"U1", "2", 15.f, 10.f, 8.f}}));
		EXPECT(bs.CreateUserComponent(u2, {{"U2", "1", 190.f, 200.f, 6.f}}));

		// Atomic replacement updates U1's pins and leaves U2 untouched.
		const std::vector<BoardState::UserComponentPin> replacement = {
		    {"U1", "1", 0.f, 0.f, 12.f},
		    {"U1", "3", 20.f, 0.f, 12.f},
		    {"U1", "4", 40.f, 0.f, 12.f},
		};
		EXPECT(bs.ReplaceUserComponentPins("U1", replacement));
		int u1Count = 0, u2Count = 0;
		for (const auto &p : bs.userComponentPins) {
			if (p.comp_name == "U1") ++u1Count;
			if (p.comp_name == "U2") ++u2Count;
		}
		EXPECT(u1Count == 3 && u2Count == 1);

		// Invalid replacement (mismatched comp_name) rolls back atomically: U1 still has 3 pins!
		EXPECT(!bs.ReplaceUserComponentPins("U1", {{"U1", "1", 1.f, 1.f, 5.f}, {"WRONG", "2", 2.f, 2.f, 5.f}}));
		u1Count = 0;
		for (const auto &p : bs.userComponentPins) if (p.comp_name == "U1") ++u1Count;
		EXPECT(u1Count == 3);
		EXPECT(bs.Close());
	}
	{
		BoardState bs;
		bs.SetFilename(boardPath);
		EXPECT(bs.Load());
		int u1Count = 0, u2Count = 0;
		for (const auto &p : bs.userComponentPins) {
			if (p.comp_name == "U1") ++u1Count;
			if (p.comp_name == "U2") ++u2Count;
		}
		EXPECT(u1Count == 3 && u2Count == 1);
		EXPECT(bs.Close());
	}
}

void TestFineTuneExtendFbga15x14To18x14() {
	using namespace FineTune;

	// 1. Verify JEDEC row label round-trip (skips I, O, Q, S, X, Z) including R -> T -> U -> V and multi-letter AA/AB.
	EXPECT(JedecRowLabel(0) == "A" && ParseJedecRowLabel("A") == 0);
	EXPECT(JedecRowLabel(14) == "R" && ParseJedecRowLabel("R") == 14);
	EXPECT(JedecRowLabel(15) == "T" && ParseJedecRowLabel("T") == 15);
	EXPECT(JedecRowLabel(16) == "U" && ParseJedecRowLabel("U") == 16);
	EXPECT(JedecRowLabel(17) == "V" && ParseJedecRowLabel("V") == 17);
	EXPECT(JedecRowLabel(19) == "Y" && ParseJedecRowLabel("Y") == 19);
	EXPECT(JedecRowLabel(20) == "AA" && ParseJedecRowLabel("AA") == 20);
	EXPECT(JedecRowLabel(21) == "AB" && ParseJedecRowLabel("AB") == 21);
	for (const char *skipped : {"I", "O", "Q", "S", "X", "Z"}) {
		EXPECT(ParseJedecRowLabel(skipped) == -1);
	}

	// 2. Build U1001 as a 15x14 FBGA (rows A..R, cols 1..5 and 10..14 with blank channel at cols 6..9 -> 150 balls).
	AddComponent::ComponentDraft draft;
	draft.body.name = "U1001";
	draft.body.x = 500.f;
	draft.body.y = 600.f;
	draft.body.side = kBoardSideTop;
	draft.layout = AddComponent::PadLayout::BallGrid;
	draft.rows = 15; // A..R
	draft.cols = 14; // 1..14
	draft.bgaSplitPitch = true;
	draft.ballPitchMm = 0.75f;
	draft.ballPitchYMm = 0.80f;
	draft.ballDiameterMm = 0.45f;
	draft.explicitBgaSize = true;
	draft.bgaWidthMm = 12.0f;
	draft.bgaHeightMm = 14.0f;
	draft.bgaBlankCols = true;
	draft.bgaBlankColStart = 6;
	draft.bgaBlankColEnd = 9;
	draft.firstPosition = 0;

	AddComponent::ComponentFootprint fp;
	EXPECT(AddComponent::BuildComponentFootprint(draft, fp) == nullptr);
	EXPECT(fp.pads.size() == 150); // 15 rows x 10 populated columns

	// Translate relative footprint pads to board position (500, 600).
	for (auto &pad : fp.pads) {
		pad.x += fp.body.x;
		pad.y += fp.body.y;
	}
	const Rect body{
	    fp.body.x - fp.body.w * 0.5f, fp.body.y - fp.body.h * 0.5f,
	    fp.body.x + fp.body.w * 0.5f, fp.body.y + fp.body.h * 0.5f,
	};

	std::vector<PinItem> pinItems;
	pinItems.reserve(fp.pads.size());
	for (const auto &pad : fp.pads) {
		pinItems.push_back({pad.number, pad.number, pad.x, pad.y, pad.diameter});
	}

	// 3. Detect the 15x14 FBGA grid in Fine-Tune.
	const float pitchXMils = 0.75f * AddComponent::kMilsPerMm;
	const float pitchYMils = 0.80f * AddComponent::kMilsPerMm;
	const float expectedRadiusMils = 0.45f * 0.5f * AddComponent::kMilsPerMm;

	const BgaGridInfo detected = DetectBgaGrid(pinItems);
	EXPECT(detected.valid);
	EXPECT(detected.RowCount() == 15);
	EXPECT(detected.ColCount() == 14);
	EXPECT(JedecRowLabel(detected.minRow) == "A");
	EXPECT(JedecRowLabel(detected.maxRow) == "R");
	EXPECT(detected.populatedCols == std::vector<int>({1, 2, 3, 4, 5, 10, 11, 12, 13, 14}));
	EXPECT(std::fabs(detected.colStep.x - pitchXMils) < 1e-2f && std::fabs(detected.colStep.y) < 1e-2f);
	EXPECT(std::fabs(detected.rowStep.x) < 1e-2f && std::fabs(detected.rowStep.y + pitchYMils) < 1e-2f);
	EXPECT(std::fabs(detected.ballRadius - expectedRadiusMils) < 1e-2f);

	// 4. Extend letters from R to V (15x14 -> 18x14) preserving blank columns 6..9 and all existing A..R pins.
	const int targetRowsToV = ParseJedecRowLabel("V") + 1;
	EXPECT(targetRowsToV == 18);

	BgaExtendParams extParams;
	extParams.targetRows = targetRowsToV;
	extParams.targetCols = 14;
	extParams.preserveBlankPattern = true;
	extParams.recenterInBody = false;

	BgaExtendResult extResult;
	EXPECT(ExtendBgaGrid(pinItems, body, extParams, extResult) == nullptr);
	EXPECT(std::fabs(extResult.existingShift.x) < 1e-6f && std::fabs(extResult.existingShift.y) < 1e-6f);
	EXPECT(extResult.addedPins.size() == 30); // 3 new rows (T, U, V) x 10 populated cols

	auto findPin = [](const std::vector<PinItem> &list, const std::string &num) -> const PinItem * {
		for (const auto &p : list) if (p.originalNumber == num) return &p;
		return nullptr;
	};

	// Verify every expected T/U/V ball exists, no S row exists, and blank cols 6..9 stay empty.
	const char *const newRows[] = {"T", "U", "V"};
	const int popCols[] = {1, 2, 3, 4, 5, 10, 11, 12, 13, 14};
	for (const char *rowLbl : newRows) {
		for (int c : popCols) {
			EXPECT(findPin(extResult.addedPins, std::string(rowLbl) + std::to_string(c)) != nullptr);
		}
		for (int blankC = 6; blankC <= 9; ++blankC) {
			EXPECT(findPin(extResult.addedPins, std::string(rowLbl) + std::to_string(blankC)) == nullptr);
		}
	}
	EXPECT(findPin(extResult.addedPins, "S1") == nullptr);

	// Verify exact geometry continuity from row R into rows T, U, V.
	const PinItem *a1  = findPin(pinItems, "A1");
	const PinItem *a14 = findPin(pinItems, "A14");
	const PinItem *r1  = findPin(pinItems, "R1");
	const PinItem *r14 = findPin(pinItems, "R14");
	const PinItem *t1  = findPin(extResult.addedPins, "T1");
	const PinItem *u1  = findPin(extResult.addedPins, "U1");
	const PinItem *v1  = findPin(extResult.addedPins, "V1");
	const PinItem *v14 = findPin(extResult.addedPins, "V14");
	EXPECT(a1 && a14 && r1 && r14 && t1 && u1 && v1 && v14);
	if (a1 && a14 && r1 && r14 && t1 && u1 && v1 && v14) {
		EXPECT(std::fabs(t1->x - r1->x) < 1e-2f && std::fabs((r1->y - t1->y) - pitchYMils) < 1e-2f);
		EXPECT(std::fabs(u1->x - r1->x) < 1e-2f && std::fabs((t1->y - u1->y) - pitchYMils) < 1e-2f);
		EXPECT(std::fabs(v1->x - r1->x) < 1e-2f && std::fabs((u1->y - v1->y) - pitchYMils) < 1e-2f);
		EXPECT(std::fabs(v14->x - a14->x) < 1e-2f && std::fabs(v14->y - v1->y) < 1e-2f);
		EXPECT(std::fabs(v1->radius - expectedRadiusMils) < 1e-2f);
	}

	// 5. Verify recenterInBody centers the combined 18x14 grid on body.Center() while preserving row pitch.
	{
		BgaExtendParams centeredParams = extParams;
		centeredParams.recenterInBody = true;
		BgaExtendResult centered;
		EXPECT(ExtendBgaGrid(pinItems, body, centeredParams, centered) == nullptr);
		EXPECT(centered.addedPins.size() == 30);
		// Adding 3 rows below R shifts the grid center down by 1.5 * pitchY, so recentering shifts up by +1.5 * pitchY.
		EXPECT(std::fabs(centered.existingShift.x) < 1e-2f);
		EXPECT(std::fabs(centered.existingShift.y - 1.5f * pitchYMils) < 1e-2f);
	}

	// 6. Persist U1001 + GND nets + Fine-Tune extension into BoardState, reload, verify 18x14 and undo back to 15x14.
	TempDir tmp("finetune_fbga_extend");
	const std::string boardPath = (tmp.path / "fbga_board.brd").u8string();
	const std::vector<std::string> gndBalls = {
	    "A2", "A4", "A11", "A13", "B1", "B14", "C3", "C5", "C10", "C12", "R2", "R4", "R11", "R13",
	};
	std::vector<std::string> addedNames;
	{
		BoardState bs;
		bs.SetFilename(boardPath);
		EXPECT(bs.Load());
		EXPECT(bs.CreateUserComponent(fp.body, fp.pads, kComponentTypeIC, true));
		for (const auto &ball : gndBalls) {
			EXPECT(bs.SetPinNet("U1001", ball, "GND"));
		}

		std::vector<BoardState::UserComponentPin> newPads;
		newPads.reserve(extResult.addedPins.size());
		for (const auto &p : extResult.addedPins) {
			newPads.push_back({"U1001", p.originalNumber, p.x, p.y, p.radius});
			addedNames.push_back(p.originalNumber);
		}
		EXPECT(bs.UpsertUserComponentPins(newPads));
		EXPECT(bs.Close());
	}
	{
		BoardState bs;
		bs.SetFilename(boardPath);
		EXPECT(bs.Load());

		std::vector<PinItem> reloaded;
		for (const auto &p : bs.userComponentPins) {
			if (p.comp_name == "U1001") reloaded.push_back({p.number, p.number, p.x, p.y, p.diameter});
		}
		EXPECT(reloaded.size() == 180); // 18 rows x 10 populated cols = FBGA-180 (18x14)
		const BgaGridInfo afterInfo = DetectBgaGrid(reloaded);
		EXPECT(afterInfo.valid);
		EXPECT(afterInfo.RowCount() == 18);
		EXPECT(afterInfo.ColCount() == 14);
		EXPECT(JedecRowLabel(afterInfo.minRow) == "A");
		EXPECT(JedecRowLabel(afterInfo.maxRow) == "V");
		EXPECT(afterInfo.populatedCols == std::vector<int>({1, 2, 3, 4, 5, 10, 11, 12, 13, 14}));
		// Existing GND net overrides must all survive the extension untouched.
		for (const auto &ball : gndBalls) {
			const auto it = bs.pinNets.find("U1001:" + ball);
			EXPECT(it != bs.pinNets.end() && it->second == "GND");
		}

		// Simulate Fine-Tune undo of the extension: remove the 30 added pins -> back to 15x14 (A..R).
		EXPECT(bs.RemoveUserComponentPins("U1001", addedNames));
		reloaded.clear();
		for (const auto &p : bs.userComponentPins) {
			if (p.comp_name == "U1001") reloaded.push_back({p.number, p.number, p.x, p.y, p.diameter});
		}
		EXPECT(reloaded.size() == 150);
		const BgaGridInfo undoneInfo = DetectBgaGrid(reloaded);
		EXPECT(undoneInfo.valid && undoneInfo.RowCount() == 15 && JedecRowLabel(undoneInfo.maxRow) == "R");
		EXPECT(bs.Close());
	}

	// 7. Bottom-side FBGA (mirrored X: colStep.x < 0) extends with the same mirrored column direction.
	{
		AddComponent::ComponentDraft botDraft = draft;
		botDraft.body.name = "U1002";
		botDraft.body.side = kBoardSideBottom;
		AddComponent::ComponentFootprint botFp;
		EXPECT(AddComponent::BuildComponentFootprint(botDraft, botFp) == nullptr);
		std::vector<PinItem> botPins;
		for (const auto &pad : botFp.pads) {
			botPins.push_back({pad.number, pad.number, pad.x + botFp.body.x, pad.y + botFp.body.y, pad.diameter});
		}
		const BgaGridInfo botInfo = DetectBgaGrid(botPins);
		EXPECT(botInfo.valid && botInfo.colStep.x < 0.f && botInfo.rowStep.y < 0.f);
		BgaExtendResult botExt;
		EXPECT(ExtendBgaGrid(botPins, body, extParams, botExt) == nullptr);
		EXPECT(botExt.addedPins.size() == 30);
		const PinItem *bv1 = findPin(botExt.addedPins, "V1");
		const PinItem *bv14 = findPin(botExt.addedPins, "V14");
		EXPECT(bv1 && bv14 && bv1->x > bv14->x); // bottom-side X mirror preserved!
	}

	// 8. One-click JEDEC GDDR6 preset application in Fine-Tune:
	//    (a) non-destructively extends 15x14 U1001 to full 18x14 GDDR6 (adds T/U/V, keeps all 150 existing pins),
	//    (b) idempotently reports already-complete once all 180 balls exist,
	//    (c) populates a blank component from scratch, and
	//    (d) supports replace mode (e.g. switching to DDR5 x16 FBGA-102).
	{
		const auto *gddr6 = AddComponent::FindFbgaPreset("GDDR6");
		EXPECT(gddr6 != nullptr);
		if (gddr6) {
			JedecPresetResult mergeRes;
			EXPECT(ApplyJedecPreset(pinItems, body, *gddr6, kBoardSideTop, false, false, mergeRes) == nullptr);
			EXPECT(!mergeRes.replaced);
			EXPECT(mergeRes.addedPins.size() == 30);
			EXPECT(findPin(mergeRes.addedPins, "T1") != nullptr);
			EXPECT(findPin(mergeRes.addedPins, "V14") != nullptr);
			EXPECT(findPin(mergeRes.addedPins, "T6") == nullptr);

			// Once merged to 180 balls, applying GDDR6 again without replace reports no missing balls.
			std::vector<PinItem> fullGddr6 = pinItems;
			fullGddr6.insert(fullGddr6.end(), mergeRes.addedPins.begin(), mergeRes.addedPins.end());
			JedecPresetResult againRes;
			EXPECT(ApplyJedecPreset(fullGddr6, body, *gddr6, kBoardSideTop, false, false, againRes) != nullptr);

			// Blank component -> full 180-ball GDDR6 centered in body.
			JedecPresetResult freshRes;
			EXPECT(ApplyJedecPreset({}, body, *gddr6, kBoardSideTop, false, false, freshRes) == nullptr);
			EXPECT(!freshRes.replaced && freshRes.addedPins.size() == 180);
			const BgaGridInfo freshInfo = DetectBgaGrid(freshRes.addedPins);
			EXPECT(freshInfo.valid && freshInfo.RowCount() == 18 && freshInfo.ColCount() == 14);
			EXPECT(JedecRowLabel(freshInfo.maxRow) == "V");

			// Replace mode -> swaps to DDR5 x16 (102 balls, A-U, cols 4-6 blank) and lists old pins for removal.
			const auto *ddr5 = AddComponent::FindFbgaPreset("DDR5 x16");
			EXPECT(ddr5 != nullptr);
			if (ddr5) {
				JedecPresetResult repRes;
				EXPECT(ApplyJedecPreset(pinItems, body, *ddr5, kBoardSideTop, true, false, repRes) == nullptr);
				EXPECT(repRes.replaced);
				EXPECT(repRes.removedNumbers.size() == 150);
				EXPECT(repRes.addedPins.size() == 102);
				EXPECT(findPin(repRes.addedPins, "U9") != nullptr);
				EXPECT(findPin(repRes.addedPins, "A5") == nullptr);
			}
		}
	}
}

void TestMathAuditRegressions() {
	// 1. FineTune::DetectBgaGrid bottom-side 1-row and 1-col chirality
	{
		using namespace FineTune;
		const std::vector<PinItem> singleRowBottom = {
		    {"A1", "A1", 100.f, 50.f, 8.f},
		    {"A2", "A2", 60.f, 50.f, 8.f},
		    {"A3", "A3", 20.f, 50.f, 8.f},
		};
		const BgaGridInfo rowInfo = DetectBgaGrid(singleRowBottom, 1);
		EXPECT(rowInfo.valid);
		EXPECT(std::fabs(rowInfo.colStep.x - (-40.f)) < 1e-3f && std::fabs(rowInfo.colStep.y) < 1e-3f);
		EXPECT(std::fabs(rowInfo.rowStep.x) < 1e-3f && std::fabs(rowInfo.rowStep.y - (-40.f)) < 1e-3f);

		const std::vector<PinItem> singleColBottom = {
		    {"A1", "A1", 100.f, 80.f, 8.f},
		    {"B1", "B1", 100.f, 40.f, 8.f},
		    {"C1", "C1", 100.f, 0.f, 8.f},
		};
		const BgaGridInfo colInfo = DetectBgaGrid(singleColBottom, 1);
		EXPECT(colInfo.valid);
		EXPECT(std::fabs(colInfo.rowStep.x) < 1e-3f && std::fabs(colInfo.rowStep.y - (-40.f)) < 1e-3f);
		EXPECT(std::fabs(colInfo.colStep.x - (-40.f)) < 1e-3f && std::fabs(colInfo.colStep.y) < 1e-3f);

		BgaExtendParams ep;
		ep.targetRows = 2;
		ep.targetCols = 3;
		ep.side = 1;
		BgaExtendResult ext;
		EXPECT(ExtendBgaGrid(singleRowBottom, {0.f, 0.f, 120.f, 100.f}, ep, ext) == nullptr);
		EXPECT(ext.addedPins.size() == 3);
		EXPECT(ext.addedPins[0].originalNumber == "B1");
		EXPECT(std::fabs(ext.addedPins[0].x - 100.f) < 1e-3f && std::fabs(ext.addedPins[0].y - 10.f) < 1e-3f);
	}

	// 2. NetColor achromatic endpoint + longHueArc & NormalizeHue(-1e-6f)
	{
		NetGradientConfig cfg;
		cfg.mode = NetGradientMode::TwoColorHSV;
		cfg.startColor = PackABGR(255, 255, 255, 255); // white (achromatic)
		cfg.endColor = PackABGR(0, 255, 0, 255);       // pure green (h = 120)
		cfg.longHueArc = true;
		cfg.overrideAlpha = false;
		const auto colors = GenerateNetColorGradient(3, cfg);
		EXPECT(colors.size() == 3);
		float r = 0.f, g = 0.f, b = 0.f, a = 0.f;
		UnpackABGRFloat(colors[1], r, g, b, a);
		EXPECT(g > r + 0.4f && g > b + 0.4f); // stays green, not magenta!

		const uint32_t tinyNeg = HSVToABGR(-1e-6f, 1.0f, 1.0f, 1.0f);
		UnpackABGRFloat(tinyNeg, r, g, b, a);
		EXPECT(r > 0.99f && g < 0.01f && b < 0.01f); // red at hue 0
	}

	// 3. ComponentSnap exact match beats non-zero dist on equal perpGap, and no transitive drift
	{
		using namespace ComponentSnap;
		Params p;
		p.viewport = {-200.f, -200.f, 400.f, 400.f};
		p.scale = 1.0f;
		p.snapPixels = 8.0f;
		p.moveAxis = 1;
		// Moving X: [80.0, 120.9] (center 100.45), Neighbor X: [80.0, 120.0] (center 100.0)
		// Low-to-low aligns exactly at target = 100.45 (dist = 0), center aligns at 100.0 (dist = 0.45).
		const Box moving{80.0f, 100.f, 120.9f, 120.f, 100.45f, 110.f, 0};
		const std::vector<Box> neighbors = {
		    {80.0f, 100.f, 120.0f, 120.f, 100.0f, 110.f, 1},
		};
		const auto res = SolveBodySnaps(moving, neighbors, p);
		EXPECT(res.snapped[0]);
		EXPECT(std::fabs(res.targetX - 100.45f) < 1e-4f);

		// Chain of candidates that previously drifted past minDist + tieEps:
		// 20x20 boxes (snapDistance = 8.0, maxPerpGap = 50.0) at increasing dist and decreasing perpGap.
		const Box mv{90.0f, 90.f, 110.0f, 110.f, 100.0f, 100.f, 0};
		const std::vector<Box> chain = {
		    {90.50f, 140.f, 110.50f, 160.f, 100.50f, 150.f, 1}, // dist=0.50, perp=30
		    {90.95f, 130.f, 110.95f, 150.f, 100.95f, 140.f, 2}, // dist=0.95, perp=20
		    {91.40f, 120.f, 111.40f, 140.f, 101.40f, 130.f, 3}, // dist=1.40, perp=10
		    {91.85f, 90.f, 111.85f, 110.f, 101.85f, 100.f, 4},  // dist=1.85, perp=0
		};
		const auto chainRes = SolveBodySnaps(mv, chain, p);
		EXPECT(chainRes.snapped[0]);
		EXPECT(std::fabs(chainRes.targetX - 100.95f) < 1e-4f);
		std::vector<Box> revChain(chain.rbegin(), chain.rend());
		const auto revRes = SolveBodySnaps(mv, revChain, p);
		EXPECT(revRes.snapped[0]);
		EXPECT(std::fabs(revRes.targetX - 100.95f) < 1e-4f);
	}

	// 4. TransistorClassifier marks NaN/+Inf vf as ecUncertain
	{
		transistor::Matrix npn{};
		npn.r[0][1] = {false, 0.70};
		npn.r[0][2] = {false, std::numeric_limits<double>::quiet_NaN()};
		const auto resNpn = transistor::Classify(npn);
		EXPECT(resNpn.device == transistor::Device::NPN);
		EXPECT(resNpn.ecUncertain);

		transistor::Matrix pnp{};
		pnp.r[1][0] = {false, std::numeric_limits<double>::infinity()};
		pnp.r[2][0] = {false, std::numeric_limits<double>::infinity()};
		const auto resPnp = transistor::Classify(pnp);
		EXPECT(resPnp.device == transistor::Device::PNP);
		EXPECT(resPnp.ecUncertain);
	}

	// 5. BoardState::SetComponentOffset rejects NaN and skips userComponentPins on merged components
	{
		TempDir tmp("math_audit_merge_offset");
		const std::string boardPath = (tmp.path / "board.brd").u8string();
		BoardState state;
		state.SetFilename(boardPath);
		EXPECT(state.Load());
		BoardState::UserComponent u1{"U1", 100.f, 100.f, 20.f, 20.f, 0, ""};
		BoardState::UserComponent u2{"U2", 140.f, 100.f, 20.f, 20.f, 0, ""};
		EXPECT(state.CreateUserComponent(u1, {{"U1", "1", 100.f, 100.f, 5.f}}, kComponentTypeTestPad, true));
		EXPECT(state.CreateUserComponent(u2, {{"U2", "1", 140.f, 100.f, 5.f}}, kComponentTypeTestPad, true));
		EXPECT(state.SetComponentMerge("U1", "U2", {}));
		EXPECT(!state.SetComponentOffset("U1", {std::numeric_limits<float>::quiet_NaN(), 0.f, 0.f, false}, 120.f, 100.f));
		EXPECT(state.SetComponentOffset("U1", {50.f, 0.f, 0.f, false}, 120.f, 100.f));
		// U1's user_component_pins must remain at pre-merge (100, 100) so merge replay does not double-shift it.
		for (const auto &pad : state.userComponentPins) {
			if (pad.comp_name == "U1") {
				EXPECT(std::fabs(pad.x - 100.f) < 1e-3f && std::fabs(pad.y - 100.f) < 1e-3f);
			}
		}
		state.Close();
	}

	// 6. vectorhulls orientation precision/overflow, VHTightenHull wraparound & corners, GetIntersection parallel
	{
		// Large coords: cross product = +2.5e9 > INT_MAX -> must still return 1 (CW)
		EXPECT(VHConvexHullOrientation({0.f, 0.f}, {0.f, 50000.f}, {50000.f, 50000.f}) == 1);
		// Sub-unit coords: cross product = -0.25 -> must return 2 (CCW), not 0
		EXPECT(VHConvexHullOrientation({0.f, 0.f}, {0.5f, 0.f}, {0.5f, 0.5f}) == 2);

		// Square with one collinear midpoint on an edge -> tightening removes only the midpoint, keeping all 4 corners.
		ImVec2 sq[5] = {{0.f, 0.f}, {0.f, 50.f}, {0.f, 100.f}, {-100.f, 100.f}, {-100.f, 0.f}};
		const int nSq = VHTightenHull(sq, 5, 0.1);
		EXPECT(nSq == 4);
		EXPECT(std::fabs(sq[0].x) < 1e-3f && std::fabs(sq[0].y) < 1e-3f);

		// Across +-pi branch cut: slight bend near -x direction should be tightened out.
		ImVec2 piPoly[4] = {{100.f, 0.f}, {0.f, 1.f}, {-100.f, 0.f}, {0.f, -100.f}};
		const int nPi = VHTightenHull(piPoly, 4, 0.1);
		EXPECT(nPi == 3);

		// Parallel segments must return false cleanly without writing NaN/Inf.
		ImVec2 hit{123.f, 456.f};
		EXPECT(!GetIntersection({0.f, 0.f}, {10.f, 0.f}, {0.f, 5.f}, {10.f, 5.f}, &hit));
		EXPECT(hit.x == 123.f && hit.y == 456.f);
	}
}

void TestDuplicateNetClassification() {
	// Ground nets -> Ground (preserved)
	for (const char *gnd : {"GND", "gnd", "AGND", "DGND", "PGND", "SGND", "GND_AUDIO",
	                        "CHASSIS_GND", "GROUND", "VSS", "AVSS", "VSSQ", "VSS_MEM", "0V", "EARTH"}) {
		EXPECT(ClassifyDuplicateNet(gnd) == EDuplicateNetKind::Ground);
		EXPECT(ShouldPreserveNetOnDuplicate(gnd));
	}

	// Power nets -> Power (preserved)
	for (const char *pwr : {"3V3", "1V8_MEM", "VMEMPHY", "VMEMIO", "3.3V", "+3.3V", "+3V3", "+3.3VS",
	                        "+5V", "+12V", "-5V", "-12V", "5V", "5V0", "5VSB", "12V", "12V_PCIE",
	                        "1V2", "1V05", "0V9", "0V75_CORE", "3V3_S0", "3V3_ALW", "1V8_AON",
	                        "P3V3_S0", "P1V8_MEM", "PP3V3_G3H", "PP1V8_S3", "PPBUS_G3H", "PPDCIN_G3H",
	                        "PPVCC_MAIN", "3P3V", "1P8V", "0P9V", "V3P3A", "+V3P3S", "+V1P8_MEM",
	                        "FBVDDQ", "FBVDD", "NVVDD", "MSVDD", "PEXVDD", "PEX_VDD", "PEX_12V",
	                        "PEX_3V3", "NV3V3", "NV1V8", "VCC", "VCCQ", "VCCIO", "AVCC", "DVCC",
	                        "VDD", "VDDQ", "VDDA", "VDDC", "VDDCI", "VDDCR_SOC", "VDD_MEM",
	                        "AVDD", "DVDD", "PVDD", "VPP", "VTT", "VEE", "VBUS", "VBAT", "VSYS",
	                        "VMAIN", "VCORE", "VGPU", "VSOC", "VRTC", "VPH_PWR", "SYS_3V3",
	                        "MEM_1V8", "B+", "DC_IN"}) {
		EXPECT(ClassifyDuplicateNet(pwr) == EDuplicateNetKind::Power);
		EXPECT(ShouldPreserveNetOnDuplicate(pwr));
	}

	// No-connect -> NoConnect (preserved)
	for (const char *nc : {"NC", "nc", "DNC", "N/C", "N.C."}) {
		EXPECT(ClassifyDuplicateNet(nc) == EDuplicateNetKind::NoConnect);
		EXPECT(ShouldPreserveNetOnDuplicate(nc));
	}

	// Unconnected -> Unconnected (not preserved, not transformed)
	EXPECT(ClassifyDuplicateNet("") == EDuplicateNetKind::Unconnected);
	EXPECT(ClassifyDuplicateNet("UNCONNECTED") == EDuplicateNetKind::Unconnected);
	EXPECT(ClassifyDuplicateNet("UNCONNECTED123") == EDuplicateNetKind::Unconnected);
	EXPECT(ClassifyDuplicateNet("foo", "UNCONNECTED") == EDuplicateNetKind::Unconnected);
	EXPECT(!ShouldPreserveNetOnDuplicate("UNCONNECTED"));

	// Signal nets (including rail-adjacent control/sense/switching pins and V-prefixed video signals) -> Signal
	for (const char *sig : {"DQ0", "FBA_DQ0", "FBA_CMD12", "FBA_WCK01_N", "CLK_P", "CS_N", "RST_N",
	                        "I2C_SDA", "I2C_SCL", "SPI_MOSI", "UART_TX", "VSYNC", "VCLK", "VDATA0",
	                        "VGA_R", "VIDEO_OUT", "VSW", "PHASE1", "SW", "LX", "BOOT", "PWM1", "GATE_H",
	                        "1V8_EN", "3V3_PG", "3V3_PWRGD", "VDD_FB", "VDD_SW", "VDD_SENSE",
	                        "GND_SENSE", "VSS_SENSE", "NVVDD_PWM1", "FBVDDQ_FB", "1V8_EN_N",
	                        "3V3_FAULT#", "PWRGD", "PWR_BTN", "PWR_EN", "3V3EN", "NET123", "N12345"}) {
		EXPECT(ClassifyDuplicateNet(sig) == EDuplicateNetKind::Signal);
		EXPECT(!ShouldPreserveNetOnDuplicate(sig));
	}

	// Renamed nets classify by display name, not raw board-file original name.
	EXPECT(ClassifyDuplicateNet("1V8_MEM", "N12345") == EDuplicateNetKind::Power);
	EXPECT(ClassifyDuplicateNet("DQ0", "N67890") == EDuplicateNetKind::Signal);

	// Prefix/suffix transformation
	EXPECT(TransformDuplicateNetName("DQ0", "CHB_", "") == "CHB_DQ0");
	EXPECT(TransformDuplicateNetName("DQ0", "", "_B") == "DQ0_B");
	EXPECT(TransformDuplicateNetName("DQ0", "U2_", "_B") == "U2_DQ0_B");
}

void TestBoardStateComponentPinMetadataBatch() {
	TempDir tmp("dup_pin_meta");
	const std::string boardPath = (tmp.path / "board.brd").u8string();

	{
		BoardState bs;
		bs.SetFilename(boardPath);
		EXPECT(bs.Load());

		BoardState::UserComponent uc;
		uc.name = "U2"; uc.x = 100.f; uc.y = 100.f; uc.w = 40.f; uc.h = 40.f;
		std::vector<BoardState::UserComponentPin> pads = {
		    {"U2", "1", 90.f, 100.f, 10.f},
		    {"U2", "2", 110.f, 100.f, 10.f},
		};
		EXPECT(bs.CreateUserComponent(uc, pads, kComponentTypeIC, true));

		// Sibling component metadata that must remain untouched when clearing U2.
		EXPECT(bs.SetPinRename("U1", "1", "SRC_IN"));
		EXPECT(bs.SetPinFunction("U1", "1", "EN"));
		EXPECT(bs.SetPinNet("U1", "1", "3V3"));

		BoardState::PinMetadataBatch batch;
		batch.renames["U2:1"] = "SRC_IN";
		batch.functions["U2:1"] = "EN";
		batch.nets["U2:1"] = "3V3";
		batch.nets["U2:2"] = "DQ0_B";
		EXPECT(bs.SetComponentPinMetadata(batch));
		EXPECT(bs.pinRenames["U2:1"] == "SRC_IN");
		EXPECT(bs.pinFunctions["U2:1"] == "EN");
		EXPECT(bs.pinNets["U2:1"] == "3V3");
		EXPECT(bs.pinNets["U2:2"] == "DQ0_B");
	}

	// Reload from SQLite and verify everything persisted, then test ClearComponentPinMetadata.
	{
		BoardState bs;
		bs.SetFilename(boardPath);
		EXPECT(bs.Load());
		EXPECT(bs.pinRenames["U2:1"] == "SRC_IN");
		EXPECT(bs.pinFunctions["U2:1"] == "EN");
		EXPECT(bs.pinNets["U2:1"] == "3V3");
		EXPECT(bs.pinNets["U2:2"] == "DQ0_B");

		EXPECT(bs.ClearComponentPinMetadata("U2"));
		EXPECT(bs.pinRenames.count("U2:1") == 0);
		EXPECT(bs.pinFunctions.count("U2:1") == 0);
		EXPECT(bs.pinNets.count("U2:1") == 0);
		EXPECT(bs.pinNets.count("U2:2") == 0);
		// Sibling U1 must be untouched.
		EXPECT(bs.pinRenames["U1:1"] == "SRC_IN");
		EXPECT(bs.pinFunctions["U1:1"] == "EN");
		EXPECT(bs.pinNets["U1:1"] == "3V3");
	}

	// Reload again to verify ClearComponentPinMetadata persisted to SQLite.
	{
		BoardState bs;
		bs.SetFilename(boardPath);
		EXPECT(bs.Load());
		EXPECT(bs.pinRenames.count("U2:1") == 0);
		EXPECT(bs.pinFunctions.count("U2:1") == 0);
		EXPECT(bs.pinNets.count("U2:1") == 0);
		EXPECT(bs.pinNets.count("U2:2") == 0);
		EXPECT(bs.pinRenames["U1:1"] == "SRC_IN");
		EXPECT(bs.pinFunctions["U1:1"] == "EN");
		EXPECT(bs.pinNets["U1:1"] == "3V3");
	}
}

std::string ToLowerAscii(std::string_view s) {
	std::string out;
	out.reserve(s.size());
	for (unsigned char c : s) {
		out.push_back(static_cast<char>(std::tolower(c)));
	}
	return out;
}

bool MatchesTestFilter(std::string_view testName, std::string_view filter) {
	if (filter.empty()) return true;
	const std::string lowerName = ToLowerAscii(testName);
	const std::string lowerFilter = ToLowerAscii(filter);
	if (lowerName.find(lowerFilter) != std::string::npos) {
		return true;
	}
	// Also accept full C++ test function names (e.g. "TestFineTuneDragSnap") when
	// the filter extends past the bare "test" prefix, while keeping "test" scoped
	// to suite names that contain "test" (e.g. FineTuneViewTransformAndHitTest).
	if (lowerFilter.size() > 4 && lowerFilter.compare(0, 4, "test") == 0) {
		const std::string prefixedName = "test" + lowerName;
		if (prefixedName.find(lowerFilter) != std::string::npos) {
			return true;
		}
	}
	return false;
}

bool MatchesAnyTestFilter(std::string_view testName, const std::vector<std::string> &filters) {
	if (filters.empty()) return true;
	for (const auto &filter : filters) {
		if (MatchesTestFilter(testName, filter)) {
			return true;
		}
	}
	return false;
}

void PrintUsage(const char *argv0, std::ostream &os) {
	const char *prog = (argv0 && argv0[0]) ? argv0 : "obv_tests";
	os << "Usage: " << prog << " [--list | -l] [--help | -h] [-f <substr> | --filter=<substr>] [--] [filter...]\n"
	   << "  Runs all test suites when no filter is given, or suites matching any\n"
	   << "  case-insensitive substring filter.\n";
}

} // namespace

int main(int argc, char **argv) {
	const char *argv0 = (argc > 0 && argv) ? argv[0] : "obv_tests";
	bool listOnly = false;
	bool endOfOptions = false;
	std::vector<std::string> filters;

	for (int i = 1; i < argc; ++i) {
		const std::string_view arg = argv[i] ? std::string_view(argv[i]) : std::string_view();
		if (!endOfOptions) {
			if (arg == "--help" || arg == "-h") {
				PrintUsage(argv0, std::cout);
				return 0;
			}
			if (arg == "--list" || arg == "-l") {
				listOnly = true;
				continue;
			}
			if (arg == "--") {
				endOfOptions = true;
				continue;
			}
			if (arg == "-f" || arg == "--filter") {
				if (i + 1 >= argc || !argv[i + 1] || argv[i + 1][0] == '\0') {
					std::cerr << "Option " << arg << " requires a non-empty substring argument.\n";
					PrintUsage(argv0, std::cerr);
					return 2;
				}
				filters.emplace_back(argv[++i]);
				continue;
			}
			if (arg.rfind("--filter=", 0) == 0) {
				const std::string_view value = arg.substr(9);
				if (value.empty()) {
					std::cerr << "Option --filter= requires a non-empty substring argument.\n";
					PrintUsage(argv0, std::cerr);
					return 2;
				}
				filters.emplace_back(value);
				continue;
			}
			if (!arg.empty() && arg[0] == '-') {
				std::cerr << "Unknown option: " << arg << "\n";
				PrintUsage(argv0, std::cerr);
				return 2;
			}
		}
		if (!arg.empty()) {
			filters.emplace_back(arg);
		}
	}

	const std::pair<const char *, std::function<void()>> tests[] = {
	    {"DatabaseFilename", TestDatabaseFilename},
	    {"BoardStateAndAnnotationsPersistence", TestBoardStateAndAnnotationsPersistence},
	    {"FormatMeasurementAndVoltage", TestFormatMeasurementAndVoltage},
	    {"Classification", TestClassification},
	    {"VectorHulls", TestVectorHulls},
	    {"TransistorClassifier", TestTransistorClassifier},
	    {"AddComponentFootprints", TestAddComponentFootprints},
	    {"FbgaFootprints", TestFbgaFootprints},
	    {"QfnMultiExposedFootprints", TestQfnMultiExposedFootprints},
	    {"NetColorsAndGradients", TestNetColorsAndGradients},
	    {"BoardOutlineResize", TestBoardOutlineResize},
	    {"ComponentSnapping", TestComponentSnapping},
	    {"FineTuneViewTransformAndHitTest", TestFineTuneViewTransformAndHitTest},
	    {"FineTuneDragSnap", TestFineTuneDragSnap},
	    {"FineTunePinOperationsAndGrid", TestFineTunePinOperationsAndGrid},
	    {"BoardStateReplaceUserComponentPins", TestBoardStateReplaceUserComponentPins},
	    {"FineTuneExtendFbga15x14To18x14", TestFineTuneExtendFbga15x14To18x14},
	    {"MathAuditRegressions", TestMathAuditRegressions},
	    {"DuplicateNetClassification", TestDuplicateNetClassification},
	    {"BoardStateComponentPinMetadataBatch", TestBoardStateComponentPinMetadataBatch},
	};
	constexpr std::size_t totalTests = sizeof(tests) / sizeof(tests[0]);

	if (listOnly) {
		std::size_t matched = 0;
		for (const auto &t : tests) {
			if (!MatchesAnyTestFilter(t.first, filters)) continue;
			std::cout << t.first << "\n";
			++matched;
		}
		if (matched == 0) {
			std::cerr << "No test suites matched filter(s). Run with --list and no filters to see available suites.\n";
			return 1;
		}
		return 0;
	}

	std::size_t ran = 0;
	for (const auto &t : tests) {
		if (!MatchesAnyTestFilter(t.first, filters)) continue;
		++ran;
		const int before = g_failed;
		t.second();
		std::cout << (g_failed == before ? "[PASS] " : "[FAIL] ") << t.first << "\n";
	}
	if (ran == 0) {
		std::cerr << "No test suites matched filter(s). Use --list to see available suites.\n";
		return 1;
	}
	if (!filters.empty()) {
		std::cout << "Ran " << ran << "/" << totalTests << " test suite(s).\n";
	}
	if (g_failed > 0) {
		std::cerr << g_failed << " assertion(s) failed.\n";
		return 1;
	}
	return 0;
}
