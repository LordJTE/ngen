// An engine in 3D, as in src/web/engine3d.js: its moving parts with their own bore, stroke, rods, valve
// timing and layout, and around them what core/engine_body.cpp makes. It has a slower crank of its own.
// Needs an OpenGL 3.3 context.
#pragma once
#include <array>
#include <memory>

#include "core/engine_body.hpp"
#include "core/topology.hpp"
#include "ngen/engine_sim.h"

namespace ngen {

struct V3; // In shapes.hpp.

class EngineView {
public:
	EngineView();
	~EngineView();
	bool start(); // Once there is a context. False when it can't draw.
	void build(const EngineSpec &spec);
	double best_turn() const; // The side that this engine looks best from.
	// Takes the pressures of this moment, from which a whole cycle builds up.
	void learn(const esim_cyl_telemetry_t *cylinders, unsigned count);
	// In pixels, from the lower left corner of the window.
	void draw(int x, int y, int width, int height, double rpm, double seconds);

	double turn = 0.55, tilt = 0.42, zoom_in = 1; // Where one looks from.
	enum Shown { Whole, Cut, Inside };
	int shown = Whole; // All of it, without its near half, or only the moving parts.
	double slower = 40;
	double crank = 0;
	double condition = 1, coolant_c = 90; // What is left of it after crashes, and how hot its water is.
	std::array<float, 180> trace{}; // Pressure for every 4 degrees, in pascal, of bangs that didn't fail.

private:
	std::array<bool, 180> heard{}; // Which of them were really there. The others are in between.
	void fill_gaps();
	// How well each cylinder burned last, and how well it burns on the screen. That one stays until its next bang.
	struct Bang {
		float real = 1, shown = 1, since = -1;
	};
	std::array<Bang, 32> bangs{};
	unsigned bang_count = 0;
	// Bangs that are weaker than the others rock the engine on its rubbers and hold up the crank.
	float lean = 0, lean_speed = 0, lag = 0, usual = 1;
	double time = 0;
	float bang(size_t cylinder, float deg);
	float pressure(float deg, float bang) const;
	V3 orange(float hot, float burns) const;
	static V3 brown(float much, float burns);
	struct Parts;
	std::unique_ptr<Parts> it;
};

} // namespace ngen
