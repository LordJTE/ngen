// Brings the sound of the light voice from its low rate to that of the speaker, see Voice.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace ngen {

class Upsampler {
public:
	// Every sample becomes so many.
	void make(int its_times) {
		times = std::max(its_times, 1);
		parts.assign(size_t(times), {});
		// How much of what the low rate can hold. Some engines whistle at the very top of it, where the pipes can't carry a
		// wave any more, and that has to stay out.
		constexpr float PI = 3.14159265f, KEEP = 0.85f;
		for (int p = 0; p < times; p++) {
			float all = 0;
			for (int i = 0; i < TAPS; i++) {
				const float x = float(i - TAPS / 2) + float(p) / float(times), turn = PI * x * KEEP, at = PI * 2 * x / float(TAPS);
				const float wave = std::fabs(turn) < 1e-4f ? 1.0f : std::sin(turn) / turn;
				// Blackman's window.
				all += parts[size_t(p)][size_t(i)] = std::fabs(x) >= TAPS / 2 ? 0.0f : wave * (0.42f + 0.5f * std::cos(at) + 0.08f * std::cos(2 * at));
			}
			for (float &each : parts[size_t(p)])
				each /= all;
		}
	}
	// How many samples of the low rate the next ones are made of.
	int needs(int count) const { return (count - 1 + (phase ? phase : times)) / times; }
	// For the other ear: both need the next one at the same moment, also when that one has only just begun to listen.
	void keep_up_with(const Upsampler &other) { phase = other.phase; }
	void pass(const float *in, float *out, int count) {
		for (int i = 0; i < count; i++) {
			if (phase == 0) {
				newest = (newest + TAPS - 1) % TAPS;
				past[newest] = past[newest + TAPS] = *in++;
			}
			const float *__restrict part = parts[size_t(phase)].data(), *__restrict from = &past[newest];
			std::array<float, 4> sum{}; // Four rows, so that the processor can take them at once.
			for (size_t k = 0; k < TAPS; k += 4)
				for (size_t j = 0; j < 4; j++)
					sum[j] += part[k + j] * from[k + j];
			out[i] = sum[0] + sum[1] + sum[2] + sum[3];
			phase = phase + 1 == times ? 0 : phase + 1;
		}
	}

private:
	static constexpr int TAPS = 32;
	int times = 1, phase = 0;
	size_t newest = 0;
	std::vector<std::array<float, TAPS>> parts;
	std::array<float, 2 * TAPS> past{}; // Twice, so that it can always be read in one go.
};

// The rush of the gas above what an Upsampler lets through. Without it an engine sounds as if through a blanket.
class Air {
public:
	void make(float its_rate) {
		rate = its_rate;
		// A plain high pass of the second order.
		const float g = std::tan(3.14159265f * 10200 / rate), k = 1.41421356f, all = 1 / (1 + g * (g + k));
		front = all, back1 = 2 * (g * g - 1) * all, back2 = (1 - g * (k - g)) * all;
	}
	// One more sample, with the loudness and the tone of RealVoice::Rush.
	float next(float loud, float tone) {
		if (tone != made_for) {
			made_for = tone;
			first = 1 - std::exp(-2 * 3.14159265f * tone / rate), second = 1 - std::exp(-2 * 3.14159265f * 2.5f * tone / rate);
		}
		luck ^= luck << 13, luck ^= luck >> 17, luck ^= luck << 5;
		low += first * (float(int32_t(luck)) * (1.0f / 2147483648.0f) - low);
		lower += second * (low - lower);
		const float in = LOUD * lower, out = front * in + z1;
		z1 = z2 - 2 * front * in - back1 * out;
		z2 = front * in - back2 * out;
		return loud * out;
	}

private:
	static constexpr float LOUD = 1.5f * 1.5f; // As in RealVoice, and what is done there to the high notes afterwards.
	float rate = 48000, front = 0, back1 = 0, back2 = 0, z1 = 0, z2 = 0;
	float made_for = -1, first = 0, second = 0, low = 0, lower = 0;
	uint32_t luck = 2463534242u;
};

} // namespace ngen
