// An engine of one's own in a handful of choices. Everything else follows from them, the way it does in
// real engines: more revs need bigger valves and longer cams, and more air needs wider pipes.
#pragma once
#include <string>
#include <vector>

#include "topology.hpp"

namespace ngen {

// Narrow is a VR: two rows so close that they share a head. A W is two of those, and a star is a radial.
enum class Rows { Inline, V60, V72, V90, Flat, V45, Narrow, W, Star, Rotary };
enum class Feed { Turbo, Airbox, Trumpets };
enum class Fuel { Petrol, Diesel };
// Where a rotary breathes in. More of it is open together with the exhaust in each next one.
enum class Ports { Side, Bridge, Peripheral };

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
	Fuel fuel = Fuel::Petrol;    // A rotary only burns petrol.
	// Only of a rotary, which has no bore and stroke. Mazda's rotors are all as big, but not as wide.
	int rotors = 2;
	double rotor_width_mm = 80;
	Ports ports = Ports::Side;
};

// The numbers of cylinders that this shape can have.
const std::vector<int> &counts_of(Rows shape);
// Those with a left and a right side, which can have an exhaust each.
bool two_sided(Rows shape);
struct Range {
	double low, high;
};
// Up to where the pistons fly apart, or a diesel has no time left to burn.
Range revs_of(const EnginePlan &plan);
Range compression_of(const EnginePlan &plan);
// Puts every number where it can be.
void put_right(EnginePlan &plan);
// Puts it right, and returns the engine. Its loudness still has to be worked out, see
// calibrate() and calibrate_real().
EngineSpec build(EnginePlan &plan);

std::string to_json(const EnginePlan &plan);
bool from_json(const std::string &text, EnginePlan &to, std::string &why);

} // namespace ngen
