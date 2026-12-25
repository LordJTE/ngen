#define MANY 4
#include "pipe_gas.inl"

#include <algorithm>
#include <cmath>

namespace live {

void PipeGas::sums_4(const Lists &gas, bool flow) {
	flow ? Work<Many>::flow(gas) : Work<Many>::settle(gas);
}

int PipeGas::add(int count, float density, float energy, float dt, float length, float area, float rubs, float soak, float new_wall) {
	constexpr float PI = 3.14159265f;
	const float new_h = dt / length, new_rub = dt * (rubs * 2 / std::sqrt(area * (4 / PI)));
	const float new_wool = dt * soak / (dt * soak + 1);
	const int first = std::max(cells, MOST_AT_ONCE) + 1;
	cells = first + count + 1;
	ends.push_back({ first, first + count - 1 });
	const size_t room = size_t(cells + 2 * MOST_AT_ONCE);
	for (std::vector<float> *list : { &m, &slow, &f0, &f1, &f2, &u, &p, &a0, &a1, &a2, &b0, &b1, &b2 })
		list->resize(room);
	// What is after the last pipe is worked on too, so it has to be something that gas can be.
	r.resize(room, density), e.resize(room, energy);
	h.resize(room, new_h), rub.resize(room, new_rub), wool.resize(room, new_wool), wall.resize(room, new_wall);
	for (size_t i = size_t(first - 1); i < room; i++) {
		r[i] = density, e[i] = energy;
		h[i] = new_h, rub[i] = new_rub, wool[i] = new_wool, wall[i] = new_wall;
	}
	return first;
}

void PipeGas::finish(float dt) {
	slowly = 1 - std::exp(dt * (-2 * 3.14159265f * 60));
#ifdef NGEN_AVX2
	__builtin_cpu_init();
	if (__builtin_cpu_supports("avx2"))
		sums = sums_8;
#endif
}

PipeGas::Lists PipeGas::lists() {
	return { r.data(), m.data(), e.data(), slow.data(), f0.data(), f1.data(), f2.data(), u.data(), p.data(),
		a0.data(), a1.data(), a2.data(), b0.data(), b1.data(), b2.data(),
		h.data(), rub.data(), wool.data(), wall.data(), ends.data(), int(ends.size()), cells, slowly };
}

} // namespace live
