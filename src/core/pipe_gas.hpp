// The gas in all pipes of an engine, moved on by one step for many cells at once. This is most of the work of
// a live engine.
//
// All pipes stand behind each other in the same lists, with a spare cell before and after each of them. So it
// doesn't matter how short a pipe is: the cells of several are worked on together.
#pragma once
#include <vector>

namespace live {

class PipeGas {
public:
	// Density, momentum and energy of the cells, and the steady part of the flow, which the wool lets through.
	std::vector<float> r, m, e, slow;
	// What goes through the faces between the cells. Face i is before cell i.
	std::vector<float> f0, f1, f2;

	// Makes room for one more pipe and gives its first cell. The length is that of a cell, and the others are
	// as in Pipe.
	int add(int cells, float density, float energy, float dt, float length, float area, float rub, float soak, float wall);
	// Call it once after the last add().
	void finish(float dt);
	// Works out what goes through all faces inside the pipes. Those at their ends are left for the engine.
	void flow() { sums(lists(), true); }
	// Moves the cells on by what went through the faces.
	void settle() { sums(lists(), false); }

private:
	static constexpr int MOST_AT_ONCE = 8;
	// The same for each cell of a pipe.
	std::vector<float> h, rub, wool, wall;
	// Speed, pressure, and the gas at the front and the back of each cell half a step later.
	std::vector<float> u, p, a0, a1, a2, b0, b1, b2;
	struct Ends { int first, last; };
	std::vector<Ends> ends;
	int cells = 0;
	float slowly = 0;

	// Everything above, without anything of the standard library.
	struct Lists {
		float *r, *m, *e, *slow, *f0, *f1, *f2, *u, *p, *a0, *a1, *a2, *b0, *b1, *b2;
		const float *h, *rub, *wool, *wall;
		const Ends *ends;
		int pipes, cells;
		float slowly;
	};
	Lists lists();
	template <class Many> struct Work;
	using Sums = void (*)(const Lists &gas, bool flow);
	static void sums_4(const Lists &gas, bool flow);
	static void sums_8(const Lists &gas, bool flow); // For processors with AVX2. Every number is the same as from the other.
	Sums sums = sums_4;
};

} // namespace live
