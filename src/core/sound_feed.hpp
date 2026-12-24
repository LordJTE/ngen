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
	return c;
}

// Moves evenly from what it did to what is wanted, in steps of 32 samples like Gunkride's ahead.cpp.
inline void play_towards(live::Engine &engine, live::Controls &now, const live::Controls &wanted, float *out, int frames) {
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
		engine.play(now, out + done, next);
		done += next;
	}
}

} // namespace ngen
