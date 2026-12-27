// One live engine, in the sound of the game or a more realistic one.
#pragma once
#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

#include "live_core.h"
#include "real_voice.hpp"
#include "sound_feed.hpp"
#include "topology.hpp"
#include "turbo_sound.hpp"
#include "upsampler.hpp"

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
	// Makes only every second sample or so, and fills in the rest. The gas then moves in steps twice as long, through
	// cells twice as big, which takes about a third of the work. The very highest notes are gone, and the rest sounds
	// nearly the same. For cars that the player doesn't sit in. Set it before load().
	bool light = false;

	// How much of the recordings is heard in Recorded, 0 to 1. Costs nothing, so the audio thread may ask it.
	void set_recordings(float share) {
		if (real)
			real->recordings = share;
	}
	// The loudness of the realistic sounds takes a moment to work out. It stays in the spec, so that this happens once.
	bool load(EngineSpec &spec, float rate, Sound which, Place where = Place::Street) {
		// Below about 22000 the pipes get too coarse for the sound of an engine.
		times = light ? std::max(1, int(std::lround(rate / 24000))) : 1;
		if (times > 1) {
			rate /= float(times);
			for (Upsampler &ear : ears)
				ear.make(times, rate * float(times));
			for (std::vector<float> *room : { &low[0], &low[1], &wheel, &breath })
				room->reserve(8192);
		}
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
		if (times == 1) {
			make(now, wanted, out, count, loud, right);
			return;
		}
		const int few = ears[0].needs(count);
		low[0].resize(size_t(few)), low[1].resize(size_t(few));
		make(now, wanted, low[0].data(), few, loud, right ? low[1].data() : nullptr);
		if (real && !real->beat.empty()) {
			// Its turbo is made at the full rate, and these are slow enough to be held.
			wheel.resize(size_t(count)), breath.resize(size_t(count));
			for (int i = 0; i < count; i++) {
				const size_t at = size_t(std::clamp(ears[0].needs(i + 1) - 1, 0, int(real->beat.size()) - 1));
				wheel[size_t(i)] = real->beat[at], breath[size_t(i)] = real->breath[at];
			}
		} else
			wheel.clear(), breath.clear();
		if (right) {
			ears[1].keep_up_with(ears[0]);
			ears[1].pass(low[1].data(), right, count);
		}
		ears[0].pass(low[0].data(), out, count);
	}
	// What its turbo felt meanwhile.
	TurboBeats beats() const {
		if (times > 1)
			return { wheel.data(), breath.data(), int(wheel.size()) };
		return real ? beats_of(*real) : TurboBeats();
	}
	bool broken() const { return real ? real->broken : old->broken; }
	const live::Engine &gas() const { return real ? real->gas : *old; }

private:
	int times = 1; // How many samples each one of a light voice becomes.
	Upsampler ears[2];
	std::vector<float> low[2], wheel, breath;
	void make(live::Controls &now, const live::Controls &wanted, float *out, int count, float &loud, float *right) {
		if (real) {
			real->start_beats();
			play_towards(*real, now, wanted, out, count, loud, right);
		} else
			play_towards(*old, now, wanted, out, count, loud, right);
	}
};

} // namespace ngen
