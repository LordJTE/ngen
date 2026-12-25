#include "loops.hpp"

#include <algorithm>
#include <cmath>

#include "parallel.hpp"

namespace ngen {

void play_loop(Loop &loop, const EngineSpec &spec, const Heard &heard, int rate) {
	constexpr double LONG_S = 1.6, BLEND_S = 0.25, SETTLE_S = 1.5;
	// Whole turns of the engine have to fit in whole samples, so it runs a hair faster or slower.
	const double cycle = 120 / spec.turns(); // Two turns, or three of a rotary, in seconds at 1 rpm.
	const double cycles = std::max(1.0, std::round(LONG_S * loop.rpm / cycle));
	const int length = int(std::lround(cycles * cycle / loop.rpm * rate)), blend = int(BLEND_S * rate);
	loop.rpm = cycles * cycle * rate / length;

	Voice voice;
	EngineSpec own = spec; // Of its own, because the others play at the same time.
	loop.broken = !voice.load(own, float(rate), heard.which, heard.place);
	if (loop.broken)
		return;
	voice.set_recordings(heard.recordings);
	if (voice.real)
		voice.real->mix.hunting = 0; // Revs that wander wouldn't fit together.
	live::Controls c;
	c.has_sim = true;
	c.rpm = float(loop.rpm);
	c.gas = loop.gas;
	c.seat = heard.seat;
	if (loop.gas && spec.turbo.boost_bar > 0)
		c.boost_bar = float(spec.turbo.boost_bar * std::clamp((loop.rpm - spec.turbo.from_rpm) / std::max(spec.turbo.full_rpm - spec.turbo.from_rpm, 1.0), 0.0, 1.0));
	live::Controls now = c;
	float loud = 1;
	std::vector<float> played(size_t(SETTLE_S * rate));
	const DenormalGuard guard;
	voice.towards(now, c, played.data(), int(played.size()), loud);
	played.resize(size_t(length + blend));
	voice.towards(now, c, played.data(), int(played.size()), loud);
	loop.broken = voice.broken() || !std::all_of(played.begin(), played.end(), [](float x) { return std::isfinite(x); });
	if (loop.broken)
		return;
	// What comes after the end fades into the beginning. Both are at the same place in a turn.
	loop.sound.assign(played.begin(), played.begin() + length);
	for (int i = 0; i < blend; i++) {
		const float part = float(i) / float(blend);
		loop.sound[size_t(i)] = played[size_t(length + i)] * (1 - part) + played[size_t(i)] * part;
	}
}

std::vector<Loop> list_loops(const EngineSpec &spec) {
	const double low = spec.idle_rpm, high = spec.redline_rpm;
	const int steps = std::max(2, int(std::ceil(std::log(high / low) / std::log(1.25))));
	std::vector<Loop> all;
	for (int gas = 1; gas >= 0; gas--)
		for (int i = 0; i <= steps; i++) {
			Loop loop;
			loop.rpm = std::round(low * std::pow(high / low, double(i) / steps) / 10) * 10;
			loop.gas = gas;
			loop.file = (gas ? "on_" : "off_") + std::to_string(std::lround(loop.rpm)) + ".wav";
			all.push_back(std::move(loop));
		}
	return all;
}

std::vector<Loop> make_loops(const EngineSpec &spec, const Heard &heard, int rate, LoopWork *work) {
	std::vector<Loop> all = list_loops(spec);
	if (work)
		work->all = int(all.size());
	parallel_for(int(all.size()), [&](int i) {
		if (work && work->stop)
			return;
		play_loop(all[size_t(i)], spec, heard, rate);
		if (work)
			work->done++;
	});
	return all;
}

} // namespace ngen
