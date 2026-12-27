// A second way to listen to the live engine, made to sound less like a computer.
//
// The gas is the same as in live::Engine, but nothing here goes through Engine::sample(), which has to
// sound like Gunkride. Measured there, a steady engine is almost a pure repeating tone up to 2000 Hz
// with hardly anything above it. Outside, no two bangs are alike: the hot, torn gas makes every
// pulse come a little early or late, it hisses while it rushes out, and the sound comes back from things.
#pragma once
#include <array>
#include <vector>

#include "convolver.hpp"
#include "live_core.h"
#include "quiet.hpp"
#include "recordings.hpp"
#include "topology.hpp"

namespace ngen {

// How much there is of everything. The usual numbers are for listening from some metres away.
struct RealMix {
	float shake = 1;      // Pulses that come early or late, and stronger or weaker.
	float torn = 1;       // The rush of the gas behind the pipe.
	float steep = 1;      // Loud waves that pile up into a front.
	float metal = 1;      // The block and the valves.
	float room = 1;       // What the ground and the things around throw back.
	float hunting = 1;    // Revs that never stand quite still.
	float whirr = 1;      // Belts, fan and chain, which never stop between two bangs.
	float scatter = 1;    // What the silencer and the engine bay smear out, so that an idle is no row of ticks.
	// How much of the pipe and the street is a recording of a real one, see recordings.hpp.
	float pipe = 1, street = 1;
	float wide = 1;       // How far things are apart in stereo.
};

class RealVoice {
public:
	// False when it can't be played. A spec without real_top gets a rough loudness, see calibrate_real().
	bool load(const EngineSpec &spec, float rate);
	// With right it plays in stereo, and out is the left ear. Both ears together are the sound without it, so
	// nothing gets lost on a phone with one speaker.
	void play(const live::Controls &wanted, float *out, int count, float *right = nullptr);
	bool broken = false;
	RealMix mix;
	// Plays the exhaust through recordings of real things instead of made up echoes. Set it before load().
	bool recorded = false;
	Place where = Place::Street; // For the recordings. Set it before load() too.
	// How much of the recordings is heard then. 0 is as good as the made up echoes alone. May change at any time.
	float recordings = 1;
	// For a rate around 24000 that should still sound like the usual one, see Voice. Set it before load().
	bool light = false;
	float loudest = 0; // Before it is evened out, like Engine::loudest.
	live::Engine gas;
	// What the wheels of a turbo feel, for each sample since start_beats(). Empty without one. TurboSound listens to it.
	std::vector<float> beat, breath;
	void start_beats() { beat.clear(), breath.clear(), air.clear(); }
	// Only of a light one: how loud its rush is at each of those samples, and how high. The part of it that is too high for
	// this rate can then be made at another one, see Air.
	struct Rush {
		float loud, tone;
	};
	std::vector<Rush> air;

private:
	struct Low { // One gentle low pass.
		float now = 0;
		float pass(float in, float part) { return now += part * (in - now); }
	};
	struct High { // What is above a pitch.
		Low once, twice;
		float pass(float in, float part) {
			in -= once.pass(in, part);
			return in - twice.pass(in, part);
		}
	};
	High edges;
	Low driven_mean, beat_soft; // Of a turbo.
	bool turbo = false;
	// How strong something has been lately.
	struct Power {
		float now = 0;
		float of(float in, float part) { return now += part * (in * in - now); }
	};
	struct Echo {
		std::vector<float> line;
		size_t at = 0;
		Low dull;
	};

	// Sends a sound round some short ways, so that it comes out spread over some hundredths of a second. Every
	// note keeps its loudness. The parts that go round are made of the parts of the ways before.
	struct Scatter {
		std::array<std::vector<float>, 5> ways;
		std::array<size_t, 5> at{};
		void make(float rate, float size);
		float pass(float in);
	};

	float bite = 0, rushing = 1; // See VoiceSpec.
	float boxed = 0; // 0 is an open pipe, and 1 a car with a good silencer.
	Scatter silencer, bay;
	Low pulse_low, metal_low, swell_slow, swell_slower;
	float rate = 48000, top = 1, metal = 0.3f, valve_noise = 0.07f;
	uint64_t luck = 0x9E3779B97F4A7C15ull;
	std::vector<float> exhaust_line, intake_line, ground_line;
	size_t line_at = 0, ground_at = 0;
	live::Bells block, ticks;
	std::vector<live::Bells> own;
	std::array<Echo, 8> echoes;
	Convolver pipe, place;
	// The recordings of big rooms would be too long to play whole. After a quarter of a second these go on.
	std::array<Echo, 8> tail;
	std::array<float, 8> tail_keeps{};
	float walls_loud = 1, ground_loud = 0, tail_loud = 0;
	float ring_on(float in, float &side);
	std::array<float, Convolver::LATE> pipe_wait{};
	size_t pipe_at = 0;
	// The convolvers are as many samples late at every rate, so at a low one they are later. These wait for them.
	struct Wait {
		std::array<float, Convolver::LATE> line{};
		size_t at = 0;
		float pass(float in, size_t samples) {
			if (samples == 0)
				return in;
			std::swap(in, line[at]);
			at = at + 1 == samples ? 0 : at + 1;
			return in;
		}
	};
	// Takes out the highest note that there is, and little else.
	struct Still {
		float in = 0, out = 0;
		float pass(float now) {
			out = 0.8f * (now + in) - 0.6f * out;
			in = now;
			return out;
		}
	};
	Still still_exhaust, still_intake;
	Quiet quiet_exhaust, quiet_intake;
	Low tick_soft, swells_slow, swells_slower;
	Wait front_wait, dry_wait, side_wait;
	size_t extra_late = 0;
	float hissing = 1; // Noise that holds fewer high notes has more of the others.
	float pipe_loud[2] = { 0, 0 };
	float heard = -1; // Follows recordings without a click. Below 0 it has yet to start.
	Low street_ground;
	Low shake_slow, shake_slower, shake_in, loud_wave, hunt_slow, hunt_slower;
	Low rush_low, rush_high, rush_dark, speed_mean, seat_dull, rumble, ground[2], band_low, band_high;
	Power exhaust_power, speed_power, block_power, tick_power, out_power;
	float ear_last = 0, ear_high = 0, last_in = 0, last_mid = 0, dc1 = 0, dc2 = 0, fade = 0;

	Low belt_low, belt_dull, belt_dark, belt_slow;
	// How loud the high notes of the engine itself are, and those of all its noise.
	High own_highs, noise_highs;
	Power own_high_power, noise_high_power;
	Low held_soft;
	// The starter: a little gear that grinds round the rim of the flywheel.
	live::Bells starter_metal;
	Low starter_speed, starter_on, starter_dull, starter_rub, starter_tooth;
	float tooth_at = 0, tooth = 1, shaft_at = 0;
	bool started = false;
	float starter(const live::Sources &now);

	// What the left ear hears more than the right one, before it is evened out.
	Low side_rush_low, side_rush_high, side_rush_dark, side_low, side_lower, side_band_low, side_band_high;
	uint64_t side_luck = 0xD1B54A32D192ED03ull; // Of its own, so that stereo changes nothing else.

	float noise(); // Evenly spread, -1 to 1.
	float side_noise();
	float made_up_room(float dry, float seat, float &side);
	float sample(const live::Controls &wanted, float *right);
};

// Runs the voice to find voice.real_top. About a second of work for three cores.
bool calibrate_real(EngineSpec &spec, bool quick = false); // Quick is as for calibrate().

} // namespace ngen
