// The sums of pipe_gas.hpp, for as many cells at once as MANY says. Built once for every processor, and once
// more for those that can do 8. Nothing here may use the standard library: the linker could then pick the
// newer version of a shared function for everybody, and that would crash an older processor.
//
// Mind the order of the sums. These files are built without -ffast-math, so the compiler keeps it, and it is the
// order that the compiler had chosen for the first version of this, which went cell by cell. That way every number
// is still the same as then, on any processor, and Gunkride's sound with it.
#include "pipe_gas.hpp"
#if defined(__SSE__)
#include <immintrin.h>
#elif defined(__wasm_simd128__)
#include <wasm_simd128.h>
#endif

namespace live {

namespace {

constexpr float G = 1.35f, R = 287.0f, P0 = 101325.0f;
constexpr float CV = R / (G - 1.0f);

typedef float Many __attribute__((vector_size(4 * MANY)));
typedef float Loose __attribute__((vector_size(4 * MANY), aligned(4), may_alias)); // Starts anywhere in a list.

inline Many get(const float *from) { return *reinterpret_cast<const Loose *>(from); }
inline void put(float *to, Many x) { *reinterpret_cast<Loose *>(to) = x; }
inline Many all(float x) { return x - Many{}; }
// If the first number makes no sense, these give the second.
inline Many lower(Many a, Many b) { return a < b ? a : b; }
inline Many higher(Many a, Many b) { return a > b ? a : b; }
inline Many size(Many x) { return x < 0 ? -x : x; }

inline Many root(Many x) {
#if defined(__AVX__) && MANY == 8
	return Many(_mm256_sqrt_ps(__m256(x)));
#elif defined(__SSE__) && MANY == 4
	return Many(_mm_sqrt_ps(__m128(x)));
#elif defined(__wasm_simd128__) && MANY == 4
	return Many(wasm_f32x4_sqrt(v128_t(x)));
#else
	for (int i = 0; i < MANY; i++)
		x[i] = __builtin_sqrtf(x[i]);
	return x;
#endif
}

// How steeply it goes from the cell before to the one after, without making new peaks.
inline Many slope(Many before, Many here, Many after) {
	const Many ab = (here - before) * (after - here);
	return ab > 0 ? ab * 2 / (after - before) : Many{};
}

} // namespace

template <class Many>
struct PipeGas::Work {
	static void flow(const Lists &gas) {
		const int from = MOST_AT_ONCE, to = gas.cells;
		const float *__restrict qr = gas.r, *__restrict qm = gas.m, *__restrict qe = gas.e, *__restrict qh = gas.h;
		float *__restrict u = gas.u, *__restrict p = gas.p;
		float *__restrict a0 = gas.a0, *__restrict a1 = gas.a1, *__restrict a2 = gas.a2;
		float *__restrict b0 = gas.b0, *__restrict b1 = gas.b1, *__restrict b2 = gas.b2;
		float *__restrict f0 = gas.f0, *__restrict f1 = gas.f1, *__restrict f2 = gas.f2;
		for (int i = from; i < to; i += MANY) {
			const Many m = get(qm + i), v = m / get(qr + i);
			put(u + i, v);
			put(p + i, (get(qe + i) - m * 0.5f * v) * (G - 1));
		}
		// Next to its end a cell sees itself, so nothing slopes there.
		float *rr = gas.r;
		const Ends *ends = gas.ends, *const last = ends + gas.pipes;
		for (; ends < last; ends++) {
			const int a = ends->first, b = ends->last;
			rr[a - 1] = rr[a], u[a - 1] = u[a], p[a - 1] = p[a];
			rr[b + 1] = rr[b], u[b + 1] = u[b], p[b + 1] = p[b];
		}
		for (int i = from; i < to; i += MANY) {
			const Many ri = get(rr + i), ui = get(u + i), pi = get(p + i), h = get(qh + i) * 0.5f;
			Many dr = slope(get(rr + i - 1), ri, get(rr + i + 1));
			Many du = slope(get(u + i - 1), ui, get(u + i + 1));
			Many dp = slope(get(p + i - 1), pi, get(p + i + 1));
			// Half a step ahead in time.
			Many r1 = ri - h * (ri * du + ui * dr);
			Many u1 = ui - h * (ui * du + dp / ri);
			Many p1 = pi - h * (ui * dp + pi * G * du);
			// A wave too steep for this would tear the gas apart.
			const auto steep = (r1 < size(dr)) | (p1 < size(dp));
			r1 = steep ? ri : r1;
			u1 = steep ? ui : u1;
			p1 = steep ? pi : p1;
			dr = steep ? Many{} : dr;
			du = steep ? Many{} : du;
			dp = steep ? Many{} : dp;
			put(a0 + i, r1 - 0.5f * dr);
			put(b0 + i, r1 + 0.5f * dr);
			put(a1 + i, u1 - 0.5f * du);
			put(b1 + i, u1 + 0.5f * du);
			put(a2 + i, p1 - 0.5f * dp);
			put(b2 + i, p1 + 0.5f * dp);
		}
		// The same as hllc() in live_core.cpp.
		for (int i = from; i < to; i += MANY) {
			const Many rl = get(b0 + i - 1), ul = get(b1 + i - 1), pl = get(b2 + i - 1), rr = get(a0 + i), ur = get(a1 + i), pr = get(a2 + i);
			const Many cl = root(pl * G / rl), cr = root(pr * G / rr);
			const Many sl = lower(ul - cl, ur - cr), sr = higher(ul + cl, ur + cr);
			const Many ml = rl * (sl - ul), mr = rr * (sr - ur);
			const Many sm = ((pr - pl) + (ul * ml - ur * mr)) / (ml - mr);
			const auto left = sm >= 0;
			const Many r = left ? rl : rr, v = left ? ul : ur, p = left ? pl : pr, s = left ? sl : sr, ms = left ? ml : mr;
			const Many e = p * (1 / (G - 1)) + r * (v * v * 0.5f);
			const Many a = r * v, b = p + v * a, c = v * (p + e);
			const auto inside = left ? sl < 0 : sr > 0;
			const Many star = ms / (s - sm);
			const Many es = (e / r + (sm - v) * (p / ms + sm)) * star;
			put(f0 + i, inside ? a + s * (star - r) : a);
			put(f1 + i, inside ? b + s * (star * sm - a) : b);
			put(f2 + i, inside ? c + s * (es - e) : c);
		}
	}

	static void settle(const Lists &gas) {
		const float least = 0.05f * P0 / (G - 1), slowly = gas.slowly;
		float *__restrict qr = gas.r, *__restrict qm = gas.m, *__restrict qe = gas.e, *__restrict qs = gas.slow;
		const float *__restrict f0 = gas.f0, *__restrict f1 = gas.f1, *__restrict f2 = gas.f2;
		const float *__restrict qh = gas.h, *__restrict qrub = gas.rub, *__restrict qwool = gas.wool, *__restrict qwall = gas.wall;
		for (int k = MOST_AT_ONCE; k < gas.cells; k += MANY) {
			const Many h = get(qh + k), rub = get(qrub + k);
			const Many r = higher(get(qr + k) + (get(f0 + k) - get(f0 + k + 1)) * h, all(0.02f));
			const Many m = get(qm + k) + (get(f1 + k) - get(f1 + k + 1)) * h;
			const Many e = get(qe + k) + (get(f2 + k) - get(f2 + k + 1)) * h;
			Many u = m / r;
			Many heat = lower(higher(e - m * 0.5f * u, all(least)), r * (CV * 3500));
			u = lower(higher(u, all(-1800.0f)), all(1800.0f));
			u /= 1 + rub * size(u);
			// The wool in a silencer soaks up the pulses and lets the steady flow through.
			const Many was = get(qs + k), steady = was + slowly * (u - was);
			put(qs + k, steady);
			u -= (u - steady) * get(qwool + k);
			// Warmth lost to the wall, by the same rubbing.
			const Many w = rub * (size(u) + 8), temp = heat * (1 / CV) / r;
			heat = (temp + (get(qwall + k) - temp) * w / (1 + w)) * (r * CV);
			put(qr + k, r);
			put(qm + k, r * u);
			put(qe + k, heat + r * u * (u * 0.5f));
		}
	}
};

} // namespace live
