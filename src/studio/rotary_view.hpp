// The moving parts of a rotary, as in src/web/rotary3d.js: rotors on their shaft, in housings of glass. X goes
// along the shaft from front to back and Y up, so the ports are at negative Z and the plugs at positive Z.
//
// It has no OpenGL in it. EngineView makes the shapes into meshes and draws what draw() tells it to.
#pragma once
#include <functional>

#include "core/topology.hpp"
#include "shapes.hpp"

namespace ngen {

class RotaryView {
public:
	explicit RotaryView(const EngineSpec &spec);

	struct Drawn {
		size_t shape;
		M4 where;
		Look look;
		V3 glow{};
		float glass = 0;    // Above 0 one sees through it.
		bool moved = false; // The shape itself has changed since the last time.
	};
	// What EngineView knows of the gas in a room.
	struct Gas {
		std::function<float(int, float)> bang;       // How well this room burns, so many degrees after its plugs.
		std::function<float(float, float)> pressure; // In pascal, at these degrees and with such a bang.
		std::function<V3(float, float)> orange, brown; // While it burns and on its way out: how much, and how well it burned.
	};
	// The crank counts whole cycles of 720 degrees, in which the shaft turns three times.
	const std::vector<Drawn> &draw(double crank, const Gas &gas);

	std::vector<Shape> shapes;
	float span = 1, mid = 0; // How wide a picture of it is, and its middle along X.

private:
	using Point = std::array<float, 2>;
	Point wall(float a, float more = 0) const;
	float flank(float share, float less = 0) const;
	float middle(int rotor) const { return (float(rotor) - float(count - 1) / 2) * pitch; }
	void fill(Shape &room, float shaft, int side) const;

	enum { SHELL, BOWL, SEALS, LINE, LOBE, MAIN, GEAR, TRACK, WHEEL, PULLEY, FRAME, WALL, PLUG, PORT, ROOMS };
	int count;
	float R, E, W, pitch, first = 0, last = 0;
	ValveSpec ports;
	std::vector<float> at;
	std::vector<Drawn> list;
};

} // namespace ngen
