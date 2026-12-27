#include "turbo_sound.hpp"

#include <algorithm>
#include <cmath>

namespace ngen {

static constexpr float PI = 3.14159265f;

TurboState turbo_state_from(const CarEngine &engine, float seat) {
	TurboState s;
	if (!engine.turbo.has_turbo)
		return s;
	s.spin = float(engine.turbo.spin);
	s.full_hz = float(engine.turbo.full_shaft_rpm / 60);
	s.bar = float(engine.turbo.max_boost_bar);
	s.gas = float(engine.opened);
	s.seat = seat;
	s.vents = engine.vents;
	s.vented = float(engine.vented_share);
	s.chatters = engine.vent_chatters;
	s.quiet = engine.turbo.quiet;
	s.shafts = engine.turbo.shafts;
	s.kind = engine.turbo.kind;
	s.wasted = float(engine.turbo.wasted);
	s.load = float(engine.turbo.boost_bar / std::max(engine.turbo.max_boost_bar, 0.01));
	return s;
}

float TurboSound::noise() {
	luck ^= luck << 13;
	luck ^= luck >> 7;
	luck ^= luck << 17;
	return float(int64_t(luck)) / 9.2233720e18f;
}

// As loud at every pitch and every width.
float TurboSound::Band::pass(float in, float hz, float narrow, float rate) {
	hz = std::clamp(hz, 1.0f, 0.4f * rate);
	const float g = std::tan(PI * hz / rate), k = 1 / narrow;
	const float middle = (a + g * (in - b)) / (1 + g * (g + k));
	const float low = b + g * middle;
	a = 2 * middle - a, b = 2 * low - b;
	return middle * k * std::sqrt(narrow * rate / hz) * 1.38f;
}

float TurboSound::blower(const TurboState &wanted, float rate, float hiss) {
	const float quick = 1 - std::exp(-2 * PI * 9 / rate);
	load += (std::clamp(wanted.load, 0.0f, 1.3f) - load) * quick;
	wobble += (noise() - wobble) * quick;
	const float turns = std::max(wanted.full_hz, 1.0f) * spin * (1 + 0.04f * wobble);
	turn += turns / rate;
	turn -= std::floor(turn);
	const float fast = std::min(spin, 1.2f), full = fast * (0.22f + 0.78f * load);
	auto note = [&](int each, float at = 0) { // So often in a turn, if it can be heard at all.
		return turns * float(each) < 0.42f * rate ? std::sin(2 * PI * (float(each) * turn + at)) : 0.0f;
	};
	// No lobe is quite like the next, so the whine comes and goes once in a turn.
	const float uneven = 1 + 0.16f * note(1) + 0.08f * note(2, 0.3f);
	switch (wanted.kind) {
		case Charger::Roots: {
			// Six pockets of air fall into the engine in each turn.
			const float lobes = note(6) + 0.55f * note(12, 0.13f) + 0.33f * note(18, 0.41f) + 0.16f * note(24, 0.2f);
			return full * uneven * (0.040f * lobes + 0.012f * note(30, 0.1f)) + full * fast * 0.006f * rush.pass(hiss, 350 + 6 * turns, 1.4f, rate) * (1 + 0.5f * note(6));
		}
		case Charger::Screw: {
			// It squeezes the air inside, and lets it out in short, high bursts.
			const float lobes = 0.7f * note(4) + note(8, 0.2f) + 0.62f * note(12, 0.37f) + 0.4f * note(16, 0.1f) + 0.2f * note(20, 0.6f);
			return full * uneven * 0.036f * lobes + full * fast * 0.004f * rush.pass(hiss, 900 + 8 * turns, 1.8f, rate);
		}
		default: {
			// The gears that speed its wheel up sing louder than the air.
			const float gears = 0.5f * note(1, 0.2f) + 0.55f * note(3, 0.1f) + 0.35f * note(5, 0.4f);
			return full * fast * 0.034f * gears + full * fast * 0.007f * rush.pass(hiss, 600 + 2.2f * turns, 1.8f, rate);
		}
	}
}

void TurboSound::add(const TurboState &wanted, float loud, float rate, float *out, int count, float *right, const TurboBeats &beats) {
	if (wanted.vents > vents && wanted.vented > 0.2f) {
		left = std::min(wanted.vented, 1.2f);
		chatters = wanted.chatters;
		open = beat = age = 0;
		vented = left, held = 1, puff_loud = 1;
		pace = 1 + 0.12f * noise(); // No two of them are alike.
	}
	vents = wanted.vents;
	if (wanted.bar <= 0 && left < 1e-3f && spin < 1e-3f && wasted * screamer < 1e-4f)
		return;
	const float quick = 1 - std::exp(-2 * PI * 12 / rate), slow = 1 - std::exp(-2 * PI * 3 / rate);
	const float size = std::sqrt(std::clamp(wanted.bar, 0.4f, 2.0f));
	// The pipes behind a big turbo hold more air, and on the gas the engine takes what is left of it.
	const float on_gas = std::max(0.0f, wanted.gas - 0.2f);
	const float fades = std::exp(-(1 + 6 * on_gas) / (0.15f * size * rate)), lets_go = std::exp(-25 * on_gas / rate);
	// A bigger wheel turns slower and whistles lower.
	const float whistle_hz = std::clamp(0.62f * wanted.full_hz, 700.0f, 1600.0f);
	for (int i = 0; i < count; i++) {
		spin += (wanted.spin - spin) * quick;
		seat += (wanted.seat - seat) * quick;
		loud_now += (loud - loud_now) * quick;
		const float strength = loud_now * size * (1 + 0.7f * seat);

		// --- The shaft is never balanced perfectly, so it hums once a turn. The blades are far above what
		// can be heard, but the air rushes through them.
		drift += (noise() - drift) * slow;
		const float hiss = noise();
		float sound = 0;
		if (wanted.kind != Charger::Turbo) {
			sound = blower(wanted, rate, hiss);
		} else {
			// Every bang gives the shaft a push, and the compressor holds it back until the next one. So the whistle
			// wavers with the engine: about a hundredth in pitch, and more in loudness.
			const float push_now = i < beats.count ? beats.wheel[i] : 0;
			sway += (3 * std::min(spin, 1.0f) * push_now - 6 * sway) / rate;
			const float hz = std::max(wanted.full_hz, 1.0f) * spin * (1 + 0.25f * drift + sway);
			turn += std::min(hz / rate, 0.45f);
			turn -= std::floor(turn);
			const float push = spin * spin * std::min(spin, 1.1f) * (1 + 0.9f * push_now);
			float tone = std::sin(2 * PI * turn) + 0.18f * std::sin(4 * PI * turn);
			if (wanted.shafts > 1) {
				// Two of them never turn quite as fast, so they beat against each other.
				drift_2 += (noise() - drift_2) * slow;
				turn_2 += std::min(hz * (1.012f + 0.4f * drift_2) / rate, 0.45f);
				turn_2 -= std::floor(turn_2);
				tone = 0.7f * (tone + std::sin(2 * PI * turn_2) + 0.18f * std::sin(4 * PI * turn_2));
			}
			sound = push * 0.026f * tone;
			sound += push * 0.004f * rush.pass(hiss, 500 + 1.1f * hz, 1.6f, rate);
			if (i < beats.count) {
				// The air that it swallows roars in the filter, more and higher the more of it there is.
				const float drawn = std::min(std::fabs(beats.breath[i]), 1.3f), other = noise();
				sound += drawn * drawn * (0.010f * gulp.pass(other, 420 + 500 * drawn, 1.1f, rate) + 0.0035f * mouth.pass(other, 1500 + 1800 * drawn, 0.9f, rate));
			}
		}

		// --- The air that has to go somewhere when the throttle closes.
		if (left > 1e-3f) {
			open += (1 - open) * std::min(1.0f, 220 / rate);
			if (chatters) {
				// The air goes back through the wheel ten times a second. It doesn't knock: each time the wheel
				// whistles, a bit lower at the end than at the start, and lower and lower as it slows down. Measured
				// from a turbo straight six: most of it is gone at once, but the rest can be heard for seconds.
				age += 1 / rate;
				held *= lets_go;
				left = vented * held * (0.7f * std::exp(-age / (0.13f * size)) + 0.3f * std::exp(-age / (1.1f * size)));
				beat += pace * 10 / rate;
				if (beat >= 1) {
					beat -= 1;
					pace = 1 + 0.15f * noise();
					puff_loud = 0.85f + 0.25f * noise();
				}
				const auto smooth = [](float x) { x = std::clamp(x, 0.0f, 1.0f); return x * x * (3 - 2 * x); };
				const float puff = smooth(beat / 0.24f) * smooth((1 - beat) / 0.55f);
				// It never goes quite silent between two of them, and nothing in it starts at once.
				const float wants = left * (0.2f + 0.8f * puff_loud * puff);
				blown += (wants - blown) * std::min(1.0f, 250 / rate);
				waver += (noise() - waver) * std::min(1.0f, 2 * PI * 25 / rate);
				const float slows = 0.3f + 0.7f * std::exp(-age / (0.45f * size));
				const float hz = whistle_hz * std::sqrt(vented) * slows * (1.07f - 0.17f * beat) * (1 + waver);
				blow += hz / rate;
				blow -= std::floor(blow);
				const float at = 2 * PI * blow;
				sound += 0.25f * blown * (std::sin(at) + 0.2f * std::sin(2 * at + 0.7f) + 0.03f * std::sin(3 * at));
				sound += 0.014f * blown * air.pass(hiss, 3600, 0.6f, rate);
				sound += 0.045f * blown * throat.pass(noise(), hz, 5, rate);
				if (left <= 2e-3f)
					left = blown = 0;
			} else {
				// A valve lets it out in one sigh that gets lower.
				left *= fades;
				// Through a pipe back into the intake, only the low part of it gets out.
				const float loud_air = wanted.quiet ? 0.016f : 0.085f, tone = wanted.quiet ? 0.5f : 1.0f;
				sound += loud_air * left * open * air.pass(hiss, pace * tone * (520 + 1500 * left), 0.9f, rate);
				sound += (wanted.quiet ? 0.022f : 0.035f) * left * open * throat.pass(noise(), pace * 330, 1.2f, rate);
			}
		}
		// --- A screamer pipe: the gas that goes past the turbine rushes straight out, without a silencer. Measured
		// from a turbo straight six, it is an even rush with most of it around 2.3 and 6 kHz. It comes on within a
		// tenth of a second and hardly pulses with the engine.
		wasted += (wanted.wasted - wasted) * std::min(1.0f, 28 / rate);
		screamer += (wanted.screamer - screamer) * quick;
		float scream = 0;
		if (wasted * screamer > 1e-4f) {
			flicker += (noise() - flicker) * std::min(1.0f, 2 * PI * 40 / rate);
			const float loose = noise();
			scream = 0.03f * deep.pass(loose, 1300, 1, rate) + 0.075f * middle.pass(loose, 2300, 2.4f, rate) + 0.065f * sharp.pass(loose, 5600, 1.8f, rate);
			scream *= screamer * wasted * size * (1 + 2 * flicker) * (1 - 0.5f * seat);
		}

		// It sits at the engine, see RealVoice::sample(), and in the seat that is straight ahead.
		const float aside = right ? 0.3f * (1 - seat) : 0;
		out[i] = std::clamp(out[i] + (1 - aside) * (strength * sound + scream), -1.0f, 1.0f);
		if (right)
			right[i] = std::clamp(right[i] + (1 + aside) * (strength * sound + scream), -1.0f, 1.0f);
	}
	if (left <= 1e-3f)
		left = 0;
}

} // namespace ngen
