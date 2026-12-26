// One live engine, in the sound of the game or a more realistic one.
#pragma once
#include <memory>

#include "live_core.h"
#include "real_voice.hpp"
#include "sound_feed.hpp"
#include "topology.hpp"
#include "turbo_sound.hpp"

namespace ngen {

inline TurboBeats beats_of(const RealVoice &voice) {
	return { voice.beat.data(), voice.breath.data(), int(voice.beat.size()) };
}

// Real is more like a real car, and Recorded is that one played through recordings of a real pipe and street.
enum class Sound { Gunkride, Real, Recorded };

// The same engine in one of its sounds.
struct Voice {
	std::unique_ptr<live::Engine> old;
	std::unique_ptr<RealVoice> real;

	// How much of the recordings is heard in Recorded, 0 to 1. Costs nothing, so the audio thread may ask it.
	void set_recordings(float share) {
		if (real)
			real->recordings = share;
	}
	// The loudness of the realistic sounds takes a moment to work out. It stays in the spec, so that this happens once.
	bool load(EngineSpec &spec, float rate, Sound which, Place where = Place::Street) {
		if (which == Sound::Gunkride) {
			old = std::make_unique<live::Engine>();
			return old->load(make_recipe(spec), rate);
		}
		real = std::make_unique<RealVoice>();
		real->recorded = which == Sound::Recorded;
		real->where = where;
		return (spec.voice.real_top > 0 || calibrate_real(spec)) && real->load(spec, rate);
	}
	void towards(live::Controls &now, const live::Controls &wanted, float *out, int count, float &loud, float *right = nullptr) {
		if (real) {
			real->start_beats();
			play_towards(*real, now, wanted, out, count, loud, right);
		} else
			play_towards(*old, now, wanted, out, count, loud, right);
	}
	// What its turbo felt meanwhile.
	TurboBeats beats() const { return real ? beats_of(*real) : TurboBeats(); }
	bool broken() const { return real ? real->broken : old->broken; }
	const live::Engine &gas() const { return real ? real->gas : *old; }
};

} // namespace ngen
