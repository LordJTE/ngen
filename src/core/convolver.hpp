// Plays a sound through recordings of how things ring. In blocks, or it would be far too much work: what
// comes out is LATE samples late.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace ngen {

class Convolver {
public:
	static constexpr size_t LATE = 64;

	// Every kernel hears the same sound. All of them have to be there before the first pass(). One that is
	// for the side comes out apart from the others.
	void add(const std::vector<float> &kernel, bool side = false) {
		Kernel k;
		k.side = side;
		for (size_t from = 0; from < kernel.size(); from += LATE) {
			Block b;
			for (size_t i = 0; i < LATE && from + i < kernel.size(); i++)
				b.re[i] = kernel[from + i];
			turn(b, false);
			k.parts.push_back(b);
		}
		if (heard.size() < k.parts.size())
			heard.resize(k.parts.size());
		kernels.push_back(std::move(k));
	}

	// Loud has a number for every kernel. One that is not heard costs nothing.
	float pass(float in, const float *loud, float *side = nullptr) {
		float out = 0;
		for (size_t i = 0; i < kernels.size(); i++)
			if (!kernels[i].side)
				out += loud[i] * kernels[i].out[at];
			else if (side)
				*side += loud[i] * kernels[i].out[at];
		last[LATE + at] = in;
		if (++at == LATE) {
			at = 0;
			work(loud);
		}
		return out;
	}

private:
	static constexpr size_t SIZE = 2 * LATE, HALF = LATE + 1;
	struct Block {
		std::array<float, SIZE> re{}, im{};
	};
	struct Kernel {
		std::vector<Block> parts;
		std::array<float, LATE> out{};
		bool side = false;
	};
	std::vector<Kernel> kernels;
	std::vector<Block> heard; // The sound of a while ago, newest at `newest`.
	size_t newest = 0, at = 0;
	std::array<float, SIZE> last{};

	// A plain fast Fourier transform.
	static void turn(Block &b, bool back) {
		static const std::array<float, SIZE> circle = [] {
			std::array<float, SIZE> c{};
			for (size_t i = 0; i < SIZE / 2; i++) {
				c[i] = float(std::cos(2 * 3.14159265358979 * double(i) / double(SIZE)));
				c[SIZE / 2 + i] = float(std::sin(2 * 3.14159265358979 * double(i) / double(SIZE)));
			}
			return c;
		}();
		for (size_t i = 1, j = 0; i < SIZE; i++) {
			size_t bit = SIZE / 2;
			for (; j & bit; bit /= 2)
				j ^= bit;
			j ^= bit;
			if (i < j)
				std::swap(b.re[i], b.re[j]), std::swap(b.im[i], b.im[j]);
		}
		for (size_t wide = 1; wide < SIZE; wide *= 2)
			for (size_t k = 0; k < wide; k++) {
				const float c = circle[k * (SIZE / 2 / wide)], s = (back ? 1 : -1) * circle[SIZE / 2 + k * (SIZE / 2 / wide)];
				for (size_t i = k; i < SIZE; i += 2 * wide) {
					const size_t j = i + wide;
					const float re = b.re[j] * c - b.im[j] * s, im = b.re[j] * s + b.im[j] * c;
					b.re[j] = b.re[i] - re, b.im[j] = b.im[i] - im;
					b.re[i] += re, b.im[i] += im;
				}
			}
	}

	void work(const float *loud) {
		newest = (newest + heard.size() - 1) % heard.size();
		Block &now = heard[newest];
		now.re = last;
		now.im.fill(0);
		turn(now, false);
		std::copy(last.begin() + LATE, last.end(), last.begin());
		for (size_t n = 0; n < kernels.size(); n++) {
			Kernel &k = kernels[n];
			if (loud[n] == 0) {
				k.out.fill(0);
				continue;
			}
			Block sum;
			for (size_t p = 0; p < k.parts.size(); p++) {
				const Block &a = heard[(newest + p) % heard.size()], &b = k.parts[p];
				for (size_t i = 0; i < HALF; i++) {
					sum.re[i] += a.re[i] * b.re[i] - a.im[i] * b.im[i];
					sum.im[i] += a.re[i] * b.im[i] + a.im[i] * b.re[i];
				}
			}
			// The upper half mirrors the lower one, as in every real sound.
			for (size_t i = HALF; i < SIZE; i++)
				sum.re[i] = sum.re[SIZE - i], sum.im[i] = -sum.im[SIZE - i];
			turn(sum, true);
			for (size_t i = 0; i < LATE; i++)
				k.out[i] = sum.re[LATE + i] / float(SIZE);
		}
	}
};

} // namespace ngen
