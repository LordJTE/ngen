// Measures an engine with the live engine itself: what the gas in its cylinders does to the crank, and
// how much air it breathes. The drivetrain then uses that, 120 times a second, without any gas sums.
#pragma once
#include <atomic>
#include <string>
#include <vector>

#include "topology.hpp"

namespace ngen {

struct CfdPoint {
	double rpm = 0;
	// Newton metres of the gas on the pistons over whole cycles, so with the pumping in it and without
	// friction. At full gas without boost and with all of it, and with a closed throttle and no spark.
	double open_nm = 0, boosted_nm = 0, closed_nm = 0;
	double friction_nm = 0; // Of rings, bearings and valves. Positive.
	// Share of the cylinders that fills with air at the pressure in front of the throttle.
	double filling = 0, boosted_filling = 0;
	double peak_bar = 0;    // Highest pressure in a cylinder at full gas and boost.
};

struct CfdCurve {
	std::vector<CfdPoint> points; // From low to high revs. Empty when it wasn't measured.
	double boost_bar = 0;         // What counts as all of the boost.

	bool ok() const { return points.size() >= 2; }
	// In between it bends from one to the next without corners, and past the ends it stays the same.
	CfdPoint at(double rpm) const;
	double peak_nm() const; // The most that reaches the flywheel, with all of the boost.
};

// How hard the mixture gets squeezed: the compression, and the root of what the turbo adds to it.
double squeeze(const EngineSpec &spec, double boost_bar);
// Share of the torque that is left when the computer fires later to keep it from knocking.
double knock_share(const EngineSpec &spec, double rpm, double boost_bar);
// What the moving air in the intake pipe pushes into the cylinder after the piston has turned, as a share
// of the filling. The gas sums lose this, because their cells are long and the valve is only a hole.
double ram_share(const EngineSpec &spec, double rpm);
// Share of the air that is left where the gas sums are too kind: the valves get too small for it at high
// revs, and at low ones the air gets warm or leaks away.
double breath_share(const EngineSpec &spec, double rpm);

struct SweepOptions {
	int steps = 18;
	double settle_s = 0.45; // Until the gas in the pipes swings steadily.
	int cycles = 6;         // How many whole cycles it measures.
	bool closed = true;     // Also with the throttle closed. Without, closed_nm stays 0.
	int only = -1;          // Measures just this one of the steps, to spread the work.
	const std::atomic<bool> *cancel = nullptr; // Stops soon after this becomes true.
};

// Takes a second or so on all cores, so never call it from the audio thread. The curve is empty when
// it was cancelled or when the sums went wrong.
CfdCurve run_cfd_sweep(const EngineSpec &spec, const SweepOptions &options = {});

// What the dyno measured of a built in engine, so that a game doesn't have to do it again. False for
// one with other parts. tools: ngen_cli --export-curves src/core/built_in_curves.inc
bool built_in_curve(const EngineSpec &spec, CfdCurve &to);

// What the maker says about a real engine.
struct DynoTarget {
	double torque_nm = 0, torque_rpm = 0, power_kw = 0, power_rpm = 0;
};

// Finds the spec.dyno that comes closest to it. Takes about half a minute on all cores. Returns how far
// off the torque still is at those two speeds and past them, as a share, or a negative number when it failed.
double fit_dyno(EngineSpec &spec, const DynoTarget &target);

} // namespace ngen
