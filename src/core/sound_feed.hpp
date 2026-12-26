// Lets the live engine follow the drivetrain, which only says something new 120 times a second.
#pragma once
#include <algorithm>

#include "drivetrain.hpp"
#include "live_core.h"

namespace ngen {

inline live::Controls controls_from(const CarEngine &engine, float seat) {
	live::Controls c;
	// As engine_revs.gd does it: the revs by their share, the gas of the pedal, and the boost that gets
	// past the throttle.
	c.rpm = float(engine.sound_rpm());
	c.gas = float(engine.opened);
	c.spark = engine.spark_on;
	c.running = !engine.stalled && engine.condition > 0;
	c.seat = seat;
	c.has_sim = true;
	c.boost_bar = float(engine.turbo.boost_bar);
	c.warmth = float(engine.temp_norm());
	c.condition = float(engine.condition);
	c.misfire = float(engine.misfire_rate);
	c.cranking = engine.cranking;
	c.antilag = engine.antilag_active;
	if (engine.turbo.has_turbo && !engine.turbo.belt())
		c.spin = float(engine.turbo.spin), c.wasted = float(engine.turbo.wasted);
	return c;
}

// How much of it to let through. An engine that stands still makes no sound, but the live engine evens
// out the loudness, and would turn up the last hiss of the gas until it sounds like a radio.
inline float loudness_for(const live::Controls &c) {
	if (c.running || c.cranking)
		return 1;
	const float share = std::clamp((c.rpm - 40) / 260, 0.0f, 1.0f);
	return share * share * (3 - 2 * share);
}

// Gunkride's sound has no sides, so both ears hear the same.
inline void play_some(live::Engine &engine, const live::Controls &now, float *out, int count, float *right) {
	engine.play(now, out, count);
	if (right)
		std::copy(out, out + count, right);
}
template <class Voice>
inline void play_some(Voice &engine, const live::Controls &now, float *out, int count, float *right) {
	engine.play(now, out, count, right);
}

// Moves evenly from what it did to what is wanted, in steps of 32 samples like Gunkride's ahead.cpp.
// Loud belongs to the engine and starts at 1.
// With right it plays in stereo, and out is the left ear.
template <class Voice> // live::Engine or RealVoice.
inline void play_towards(Voice &engine, live::Controls &now, const live::Controls &wanted, float *out, int frames, float &loud, float *right = nullptr) {
	const float rpm = now.rpm, gas = now.gas, boost = now.boost_bar, seat = now.seat;
	now = wanted;
	now.rpm = rpm, now.gas = gas, now.boost_bar = boost, now.seat = seat;
	for (int done = 0; done < frames;) {
		const int next = std::min(32, frames - done);
		const float part = float(next) / float(frames - done);
		now.rpm += (wanted.rpm - now.rpm) * part;
		now.gas += (wanted.gas - now.gas) * part;
		now.boost_bar += (wanted.boost_bar - now.boost_bar) * part;
		now.seat += (wanted.seat - now.seat) * part;
		const float before = loudness_for(now);
		play_some(engine, now, out + done, next, right ? right + done : nullptr);
		if (loud != 1 || before != 1)
			for (int i = done; i < done + next; i++) {
				// Over about 20 ms, so that a start or a stall never clicks.
				loud += (before - loud) * 0.001f;
				out[i] *= loud;
				if (right)
					right[i] *= loud;
			}
		if (before == 1 && loud > 0.999f)
			loud = 1;
		done += next;
	}
}

} // namespace ngen
