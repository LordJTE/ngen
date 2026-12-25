// What each engine looks like from the outside: block, head, covers, manifolds, turbo and belts, as
// triangles. The web page and Studio draw them around the moving parts, which they make themselves.
//
// Metres, with X along the crankshaft from the pulley to the flywheel, Y up, and the crank at 0.
#pragma once
#include <array>
#include <vector>

#include "core/topology.hpp"

namespace ngen {

// How the cylinders stand and what opens their valves.
struct EngineLayout {
	std::vector<float> banks{ 0 }; // Degrees from upright, towards +Z.
	std::vector<int> bank;         // For each cylinder, which of them it is in.
	int valves = 4;                // In each cylinder. None in a two stroke that has ports for all.
	bool all_out = false;          // Every valve lets the exhaust out, in a two stroke with a blower.
	bool single = false;           // One camshaft above a row of upright valves.
	bool side = false;             // The valves stand upside down beside the cylinder.
	bool star = false;             // All around the crank, each a bank of its own.
	std::vector<float> lean;       // Degrees that each cylinder leans beside its bank.
	std::vector<float> x;          // Where each one is along the crank, in bores.
	float pitch = 1.14f;           // From one to the next in a row, in bores.
	bool mirrored = false;         // Of one row: its intake is on -Z, which is the right when it lies along the car.
	// The side of a bank that its intake is on, 1 for +Z before it leans. In a V that is the inside.
	float intake_side(size_t which) const { return star ? 1.0f : banks.size() > 1 ? (banks[which] > 0 ? -1.0f : 1.0f) : mirrored ? -1.0f : 1.0f; }
};
EngineLayout layout_of(const EngineSpec &spec);

struct BodyPart {
	std::array<float, 3> colour{};
	float rough = 0.5f, metal = 0, grain = 0; // Grain is how coarse the casting or the paint is.
	// Turns of it for one of the crank, around a line along X. A multiple of a half, or 0 when it stands still.
	float turns = 0, y = 0, z = 0;
	std::vector<float> corners; // Of triangles: x y z, and the way it faces.
};

struct EngineBody {
	EngineLayout layout;
	std::vector<BodyPart> parts;
	// Cut open, what is on this side of the crank is gone. The other side when one looks from there,
	// unless it is always the top.
	std::array<float, 3> cut{ 0, 0, 1 };
	bool cut_top = false;
	float pulley_x = 0;                     // Where the crank's own pulley goes.
	float pulley = 1, wheel = 1;            // How big that and the flywheel are, next to the usual ones.
	float turn = 0.55f;                     // Where it looks best from: 0 is from +Z, and half a turn from -Z.
	std::array<float, 3> low{}, high{};     // The box around all of it.
};
EngineBody make_body(const EngineSpec &spec);

} // namespace ngen
