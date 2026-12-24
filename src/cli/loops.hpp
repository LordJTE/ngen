// Short pieces of an engine that holds its revs, which repeat without a seam. For the many other cars of a
// game, that can't all be simulated.
#pragma once
#include <string>
#include <vector>

#include "core/voice.hpp"

namespace ngen {

struct Loop {
	std::string file; // on_3000.wav or off_3000.wav.
	double rpm = 0;
	bool gas = false;
	std::vector<float> sound;
	bool broken = false;
};

// From idle to the limiter, close enough together that a game can bend each one to the next.
std::vector<Loop> make_loops(const EngineSpec &spec, Sound which, float recordings, float seat, int rate);

} // namespace ngen
