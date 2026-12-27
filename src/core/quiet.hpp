// Takes the noise of rounding out of what comes from a pipe.
//
// The gas is worked out with 32 bit numbers, and the sound is the tiny difference between two of them. So there is a
// hiss in it that never stops, even while the engine stands still. It is the same for every engine, but one with a good
// silencer is so quiet itself that the hiss was all there was above 1000 Hz. Nothing of the engine can be heard in there,
// so everything above the highest note that still stands out goes.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>

namespace ngen {

class Quiet {
public:
	// The loudness of the noise, from live::Engine::rounding().
	void make(float new_rate, float noise) {
		*this = Quiet();
		rate = new_rate;
		floor = noise * noise;
		for (size_t i = 0; i < above.size(); i++)
			above[i].set(LOWEST * float(1 << i), rate);
		follow();
	}
	float pass(float in) {
		if (floor <= 0)
			return in;
		const float ear = 1 / (0.03f * rate);
		for (size_t i = 0; i < above.size(); i++) {
			const float high = above[i].high(in);
			loud[i] += ear * (high * high - loud[i]);
		}
		if (++since >= 32)
			follow();
		return through.low(in);
	}
	// The highest note that it lets through now.
	float up_to() const { return LOWEST * std::exp2(open); }

private:
	static constexpr float LOWEST = 700;
	struct Four { // Four poles, as flat as can be.
		float g = 0;
		std::array<float, 4> s{};
		void set(float hz, float rate) { g = std::tan(3.14159265f * std::min(hz, 0.45f * rate) / rate); }
		float two(float in, float damp, size_t at, bool high) {
			const float top = (in - (damp + g) * s[at] - s[at + 1]) / (1 + g * (damp + g));
			const float middle = g * top + s[at], low = g * middle + s[at + 1];
			s[at] = g * top + middle, s[at + 1] = g * middle + low;
			return high ? top : low;
		}
		float high(float in) { return two(two(in, 1.8478f, 0, true), 0.7654f, 2, true); }
		float low(float in) { return two(two(in, 1.8478f, 0, false), 0.7654f, 2, false); }
	};
	std::array<Four, 5> above;
	std::array<float, 5> loud{};
	Four through;
	float rate = 48000, floor = 0, open = 0;
	int since = 0;
	void follow() {
		// Each octave opens the next one, as far as there is more in it than noise.
		float wish = 0, so_far = 1;
		for (size_t i = 0; i < above.size(); i++) {
			so_far *= std::clamp((loud[i] / floor - 1.3f) / 3, 0.0f, 1.0f);
			wish += so_far * (i + 1 < above.size() ? 1.0f : 0.9f);
		}
		// It opens at once for a bang, and closes slowly, so that nobody hears it move.
		const float part = 32 / rate;
		open += (wish - open) * std::min(part / (wish > open ? 0.01f : 0.25f), 1.0f);
		through.set(up_to(), rate);
		since = 0;
	}
};

} // namespace ngen
