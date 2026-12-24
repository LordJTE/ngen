// One live engine, in the sound of the game or the realistic one.
#pragma once
#include <memory>

#include "live_core.h"
#include "real_voice.hpp"
#include "sound_feed.hpp"
#include "topology.hpp"

namespace ngen {

// The same engine in one of its two sounds.
struct Voice {
	std::unique_ptr<live::Engine> old;
	std::unique_ptr<RealVoice> real;

	bool load(const EngineSpec &spec, float rate, bool realistic) {
		if (!realistic) {
			old = std::make_unique<live::Engine>();
			return old->load(make_recipe(spec), rate);
		}
		real = std::make_unique<RealVoice>();
		EngineSpec heard = spec;
		return (heard.voice.real_top > 0 || calibrate_real(heard)) && real->load(heard, rate);
	}
	void towards(live::Controls &now, const live::Controls &wanted, float *out, int count, float &loud) {
		if (real)
			play_towards(*real, now, wanted, out, count, loud);
		else
			play_towards(*old, now, wanted, out, count, loud);
	}
	bool broken() const { return real ? real->broken : old->broken; }
	const live::Engine &gas() const { return real ? real->gas : *old; }
};

} // namespace ngen
