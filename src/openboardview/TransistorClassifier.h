#pragma once

#include <string>

// Pure logic for identifying an unknown three-terminal semiconductor from the
// six ordered diode-mode probe measurements taken across its legs. No UI and no
// hardware in here: fill in a Matrix, get back a Result. Kept out of BoardView
// so the decision table stays readable and testable on its own.
namespace transistor {

// One ordered measurement: RED probe on leg a, BLACK probe on leg b, meter in
// diode-test mode.
struct PairReading {
	bool open  = true; // meter reported an open circuit (no conduction)
	double vf  = 0.0;  // forward voltage drop in volts; meaningless when open
};

// r[red][black] for red, black in 0..2. The three r[i][i] entries are unused.
struct Matrix {
	PairReading r[3][3];
};

enum class Device {
	Unknown,
	Diode,       // reserved; the 3-leg one-junction case is reported as MOSFET
	NPN,         // bipolar, base is the common anode of both junctions
	PNP,         // bipolar, base is the common cathode of both junctions
	NMOSorPMOS,  // enhancement MOSFET: gate isolated, body diode on the other two
	Resistive,   // a leg pair conducts both ways (resistor, coil, charged gate…)
};

struct Result {
	Device device = Device::Unknown;

	// Leg indices 0..2, or -1 when not applicable / not determined.
	int legBaseGate       = -1; // base (BJT) or gate (MOSFET)
	int legCollectorDrain = -1;
	int legEmitterSource  = -1;
	int legAnode          = -1; // body-diode anode (MOSFET) / involved leg (Resistive)
	int legCathode        = -1; // body-diode cathode (MOSFET) / involved leg (Resistive)

	float confidence = 0.0f; // rough 0..1
	bool ecUncertain = false; // BJT emitter/collector split is only a guess

	std::string summary; // one-line verdict
	std::string detail;  // caveats, reasoning, manual follow-up
};

Result Classify(const Matrix &m);

const char *DeviceName(Device d);

} // namespace transistor
