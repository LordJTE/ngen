// An engine of one's own in a handful of choices. Everything else follows from them, the way it does in
// real engines: more revs need bigger valves and longer cams, and more air needs wider pipes.
#pragma once
#include <string>
#include <vector>

#include "topology.hpp"

namespace ngen {

enum class Rows { Inline, V60, V72, V90, Flat };
enum class Feed { Turbo, Airbox, Trumpets };

struct EnginePlan {
	std::string title = "My engine";
	Rows shape = Rows::Inline;
	int cylinders = 4;
	double bore_mm = 86, stroke_mm = 86, compression = 9.5;
	double redline_rpm = 7000;
	Feed breathing = Feed::Airbox;
	double boost_bar = 0.8;      // Only with a turbo.
	bool cross_plane = true;     // Only a V8 of 90 degrees: the crank that makes it burble.
	double intake_cm = 32;       // From the throttle's box to the valves.
	double header_cm = 45;       // From the valves to where the pipes meet.
	double header_width = 1, tail_width = 1; // Beside what fits its power.
	double uneven = 0.1;         // How different the headers are in length, 0 to 1.
	bool two_exhausts = true;    // One for each side of a V or a flat engine.
	double tail_m = 1.8;
};

// The numbers of cylinders that this shape can have.
const std::vector<int> &counts_of(Rows shape);
// How fast it may turn before the pistons fly apart.
double fastest_for(double stroke_mm);
// Puts every number where it can be, and returns the engine. Its loudness still has to be worked out, see
// calibrate() and calibrate_real().
EngineSpec build(EnginePlan &plan);

std::string to_json(const EnginePlan &plan);
bool from_json(const std::string &text, EnginePlan &to, std::string &why);

} // namespace ngen
