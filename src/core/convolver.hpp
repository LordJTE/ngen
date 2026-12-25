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
			k.parts.push_back(half_of(b));
		}
		if (heard.size() < k.parts.size())
			heard.resize(k.parts.size());
		kernels.push_back(std::move(k));
	}

	// Loud has a number for every kernel. One that is not heard costs nothing.
	float pass(float in, const float *loud, float *side = nullptr) {
		if (heard.empty())
			return 0;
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
	// The upper half mirrors the lower one, as in every real sound, so only this much has to be kept. All of them
	// are gone through for every block, so the smaller they are the better. It is rounded up to whole eights.
	struct Half {
		static constexpr size_t ROOM = (HALF + 7) / 8 * 8;
		std::array<float, ROOM> re, im;
	};
	static Half half_of(const Block &b) {
		Half h;
		std::copy_n(b.re.begin(), Half::ROOM, h.re.begin());
		std::copy_n(b.im.begin(), Half::ROOM, h.im.begin());
		return h;
	}
	struct Kernel {
		std::vector<Half> parts;
		std::array<float, LATE> out{};
		bool side = false;
	};
	std::vector<Kernel> kernels;
	std::vector<Half> heard; // The sound of a while ago, newest at `newest`.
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

	// Adds each piece of sound times its part of the kernel.
	__attribute__((always_inline)) static inline void add_products(Block &sum, const Half *sound, const Half *part, size_t count) {
		float *__restrict re = sum.re.data(), *__restrict im = sum.im.data();
		for (const Half *end = sound + count; sound < end; sound++, part++) {
			const float *__restrict ar = sound->re.data(), *__restrict ai = sound->im.data();
			const float *__restrict br = part->re.data(), *__restrict bi = part->im.data();
			for (size_t i = 0; i < Half::ROOM; i++) {
				re[i] += ar[i] * br[i] - ai[i] * bi[i];
				im[i] += ar[i] * bi[i] + ai[i] * br[i];
			}
		}
	}
	using AddUp = void (*)(Block &, const Half *, const Half *, size_t);
	static void add_4(Block &sum, const Half *sound, const Half *part, size_t count) { add_products(sum, sound, part, count); }
#if defined(__x86_64__) && defined(__GNUC__)
	// Eight at once instead of four, with the same result.
	__attribute__((target("avx2"))) static void add_8(Block &sum, const Half *sound, const Half *part, size_t count) {
		add_products(sum, sound, part, count);
	}
	static AddUp add_up() {
		static const AddUp best = __builtin_cpu_supports("avx2") ? add_8 : add_4;
		return best;
	}
#else
	static AddUp add_up() { return add_4; }
#endif

	void work(const float *loud) {
		newest = (newest + heard.size() - 1) % heard.size();
		Block now;
		now.re = last;
		turn(now, false);
		heard[newest] = half_of(now);
		std::copy(last.begin() + LATE, last.end(), last.begin());
		for (size_t n = 0; n < kernels.size(); n++) {
			Kernel &k = kernels[n];
			if (loud[n] == 0) {
				k.out.fill(0);
				continue;
			}
			Block sum;
			// The newest sound is at `newest`, and older ones after it, until the list starts again.
			const size_t first = std::min(k.parts.size(), heard.size() - newest);
			const auto add = add_up();
			add(sum, &heard[newest], k.parts.data(), first);
			add(sum, heard.data(), k.parts.data() + first, k.parts.size() - first);
			for (size_t i = HALF; i < SIZE; i++)
				sum.re[i] = sum.re[SIZE - i], sum.im[i] = -sum.im[SIZE - i];
			turn(sum, true);
			for (size_t i = 0; i < LATE; i++)
				k.out[i] = sum.re[LATE + i] / float(SIZE);
		}
	}
};

} // namespace ngen
