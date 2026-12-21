#include "TransistorClassifier.h"

#include <cmath>
#include <cstdio>

namespace transistor {

const char *DeviceName(Device d) {
	switch (d) {
		case Device::Unknown:    return "Unknown";
		case Device::Diode:      return "Diode / 2-pin";
		case Device::NPN:        return "NPN BJT";
		case Device::PNP:        return "PNP BJT";
		case Device::NMOSorPMOS: return "Enhancement MOSFET";
		case Device::Resistive:  return "Resistive path";
	}
	return "?";
}

namespace {

const char *legName(int i) {
	static const char *n[3] = {"1", "2", "3"};
	return (i >= 0 && i < 3) ? n[i] : "?";
}

struct Pair {
	int a, b;
};

// The two legs other than x, ascending (so a < b).
Pair others(int x) {
	Pair p{-1, -1};
	for (int i = 0; i < 3; i++) {
		if (i == x) continue;
		if (p.a < 0)
			p.a = i;
		else
			p.b = i;
	}
	return p;
}

} // namespace

Result Classify(const Matrix &m) {
	Result res;

	auto cond = [&](int r, int b) { return !m.r[r][b].open; };
	auto vf   = [&](int r, int b) { return m.r[r][b].vf; };

	char buf[640];

	// ── 1. Bipolar: one leg forms a junction to each of the other two ────
	for (int b = 0; b < 3; b++) {
		Pair o = others(b);
		int x = o.a, y = o.b;

		// NPN — base is the anode: RED on the base conducts to each other
		// leg, and every reverse direction is blocked.
		if (cond(b, x) && cond(b, y) && !cond(x, b) && !cond(y, b)) {
			int emitter   = (vf(b, x) >= vf(b, y)) ? x : y;
			int collector = (emitter == x) ? y : x;
			bool ceLeak   = cond(x, y) || cond(y, x);
			bool cleanVf  = vf(b, x) > 0.25 && vf(b, x) < 1.0 && vf(b, y) > 0.25 && vf(b, y) < 1.0;

			res.device            = Device::NPN;
			res.legBaseGate       = b;
			res.legEmitterSource  = emitter;
			res.legCollectorDrain = collector;
			const double v1 = vf(b, x), v2 = vf(b, y);
			res.ecUncertain       = !std::isfinite(v1) || !std::isfinite(v2) || std::fabs(v1 - v2) < 0.03;
			res.confidence        = (cleanVf && !ceLeak) ? 0.9f : 0.65f;

			snprintf(buf, sizeof(buf),
			    "NPN bipolar transistor. Base = leg %s. Collector = leg %s, emitter = leg %s%s.",
			    legName(b), legName(collector), legName(emitter),
			    res.ecUncertain ? " (collector/emitter tentative)" : "");
			res.summary = buf;

			snprintf(buf, sizeof(buf),
			    "Base->emitter drop %.3f V, base->collector drop %.3f V; both junctions block "
			    "in reverse. Collector/emitter were assigned by the rule \"the higher "
			    "base-junction drop is the emitter\", which is only a heuristic \xe2\x80\x94 check "
			    "the datasheet if the distinction matters.%s",
			    vf(b, emitter), vf(b, collector),
			    ceLeak ? " The collector-emitter path is not fully open: possible Darlington or a "
			             "part with a built-in base-emitter resistor."
			           : "");
			res.detail = buf;
			return res;
		}

		// PNP — base is the cathode: the other legs conduct into the base.
		if (cond(x, b) && cond(y, b) && !cond(b, x) && !cond(b, y)) {
			int emitter   = (vf(x, b) >= vf(y, b)) ? x : y;
			int collector = (emitter == x) ? y : x;
			bool ceLeak   = cond(x, y) || cond(y, x);
			bool cleanVf  = vf(x, b) > 0.25 && vf(x, b) < 1.0 && vf(y, b) > 0.25 && vf(y, b) < 1.0;

			res.device            = Device::PNP;
			res.legBaseGate       = b;
			res.legEmitterSource  = emitter;
			res.legCollectorDrain = collector;
			const double v1 = vf(x, b), v2 = vf(y, b);
			res.ecUncertain       = !std::isfinite(v1) || !std::isfinite(v2) || std::fabs(v1 - v2) < 0.03;
			res.confidence        = (cleanVf && !ceLeak) ? 0.9f : 0.65f;

			snprintf(buf, sizeof(buf),
			    "PNP bipolar transistor. Base = leg %s. Collector = leg %s, emitter = leg %s%s.",
			    legName(b), legName(collector), legName(emitter),
			    res.ecUncertain ? " (collector/emitter tentative)" : "");
			res.summary = buf;

			snprintf(buf, sizeof(buf),
			    "Emitter->base drop %.3f V, collector->base drop %.3f V; both junctions block "
			    "in reverse. Collector/emitter were assigned by the rule \"the higher "
			    "base-junction drop is the emitter\", which is only a heuristic \xe2\x80\x94 check "
			    "the datasheet if the distinction matters.%s",
			    vf(emitter, b), vf(collector, b),
			    ceLeak ? " The collector-emitter path is not fully open: possible Darlington or a "
			             "part with a built-in base-emitter resistor."
			           : "");
			res.detail = buf;
			return res;
		}
	}

	// ── 2. MOSFET (or plain diode): one isolated leg + a single body diode ──
	for (int g = 0; g < 3; g++) {
		Pair o = others(g);
		int x = o.a, y = o.b;

		bool gateIsolated = !cond(g, x) && !cond(x, g) && !cond(g, y) && !cond(y, g);
		if (!gateIsolated) continue;

		bool fwd = cond(x, y) && !cond(y, x); // conducts with RED on x
		bool rev = cond(y, x) && !cond(x, y); // conducts with RED on y
		if (!fwd && !rev) break;              // gate isolated but no body diode -> unknown

		int anode   = fwd ? x : y;
		int cathode = fwd ? y : x;

		res.device      = Device::NMOSorPMOS;
		res.legBaseGate = g;
		res.legAnode    = anode;
		res.legCathode  = cathode;
		res.confidence  = 0.6f;

		snprintf(buf, sizeof(buf),
		    "Enhancement-mode MOSFET. Gate = leg %s. Body diode points from leg %s to leg %s.",
		    legName(g), legName(anode), legName(cathode));
		res.summary = buf;

		snprintf(buf, sizeof(buf),
		    "Leg %s is isolated from both others in diode mode (no gate conduction), and the "
		    "remaining pair shows a single %.3f V diode drop. That body-diode direction fits "
		    "either an N-channel MOSFET (source = leg %s, drain = leg %s) or a P-channel MOSFET "
		    "(drain = leg %s, source = leg %s). Junction measurements alone cannot tell N from "
		    "P \xe2\x80\x94 apply a gate bias or read the markings. If this is really a two-pin "
		    "diode, leg %s is just unconnected (anode = leg %s, cathode = leg %s).",
		    legName(g), vf(anode, cathode), legName(anode), legName(cathode), legName(anode),
		    legName(cathode), legName(g), legName(anode), legName(cathode));
		res.detail = buf;
		return res;
	}

	// ── 3. Resistive / charged gate: some pair conducts both ways ────────
	for (int i = 0; i < 3; i++) {
		for (int j = i + 1; j < 3; j++) {
			if (cond(i, j) && cond(j, i)) {
				double v = (vf(i, j) + vf(j, i)) * 0.5;
				res.device     = Device::Resistive;
				res.legAnode   = i;
				res.legCathode = j;
				res.confidence = 0.4f;

				snprintf(buf, sizeof(buf),
				    "Legs %s and %s conduct in both directions (~%.3f V).", legName(i), legName(j),
				    v);
				res.summary = buf;
				res.detail =
				    "That is a resistor, an inductor/coil, a shorted junction, or a MOSFET whose "
				    "gate is still charged so the channel is latched on. If you are testing a "
				    "MOSFET, short all three legs together for a moment to drain the gate, then "
				    "run the classifier again.";
				return res;
			}
		}
	}

	// ── 4. Nothing recognisable ─────────────────────────────────────────
	res.device     = Device::Unknown;
	res.confidence  = 0.0f;
	res.summary     = "Couldn't match a standard 3-terminal semiconductor.";
	res.detail =
	    "Check the reading matrix. Common causes: the part is still in-circuit, it is a "
	    "Darlington or has built-in resistors, it is an SCR/triac or a voltage regulator, all "
	    "junctions read open (poor probe contact), or the device is damaged.";
	return res;
}

} // namespace transistor
