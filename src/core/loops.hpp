// Short pieces of an engine that holds its revs, which repeat without a seam. For the many other cars of a
// game, that can't all be simulated.
#pragma once
#include <atomic>
#include <string>
#include <vector>

#include "voice.hpp"

namespace ngen {

struct Loop {
	std::string file; // on_3000.wav or off_3000.wav.
	double rpm = 0;
	bool gas = false;
	std::vector<float> sound;
	bool broken = false;
};

// Which of its sounds, and from where.
struct Heard {
	Sound which = Sound::Real;
	Place place = Place::Street;
	float recordings = 1; // How much of them, in Recorded.
	float seat = 0;       // 0 behind the car, and 1 in it.
};

// For whoever waits: how many are done, and a way to stop early. What wasn't made then is empty.
struct LoopWork {
	std::atomic<int> done{ 0 }, all{ 0 };
	std::atomic<bool> stop{ false };
};

// From idle to the limiter, close enough together that a game can bend each one to the next. These have no sound yet.
std::vector<Loop> list_loops(const EngineSpec &spec);
void play_loop(Loop &loop, const EngineSpec &spec, const Heard &heard, int rate);
// All of them, on all cores but one.
std::vector<Loop> make_loops(const EngineSpec &spec, const Heard &heard, int rate, LoopWork *work = nullptr);

} // namespace ngen
