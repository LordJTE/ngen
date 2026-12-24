#include "rotary_view.hpp"

namespace ngen {

// Where one piece of an outline faces at one of its two corners: a bend is smooth and a corner stays sharp.
static V3 facing(const Line &line, size_t piece, bool at_end) {
	const size_t n = line.size();
	auto way = [&](size_t i) {
		const auto &p = line[i % n], &q = line[(i + 1) % n];
		const float along = std::max(hypotf(q[0] - p[0], q[1] - p[1]), 1e-9f);
		return V3{ 0, (q[1] - p[1]) / along, (p[0] - q[0]) / along };
	};
	const V3 a = way(piece), b = way(at_end ? piece + 1 : piece + n - 1);
	if (a.y * b.y + a.z * b.z < 0.9f)
		return a;
	const float along = hypotf(a.y + b.y, a.z + b.z);
	return { 0, (a.y + b.y) / along, (a.z + b.z) / along };
}

// A plate with a hole through it, along X. Both outlines have the same number of corners.
static Shape plate(const Line &outer, const Line &inner, float wide) {
	Shape o;
	const float h = wide / 2;
	for (size_t i = 0; i < outer.size(); i++) {
		const size_t j = (i + 1) % outer.size();
		for (float s : { -1.0f, 1.0f }) {
			auto v = [&](const std::array<float, 2> &p) { return Corner{ { s * h, p[0], p[1] }, { s, 0, 0 } }; };
			tri(o, v(outer[i]), v(outer[j]), v(inner[j]));
			tri(o, v(outer[i]), v(inner[j]), v(inner[i]));
		}
		for (const Line *line : { &outer, &inner }) {
			const float way = line == &outer ? 1.0f : -1.0f;
			auto v = [&](float x, size_t k, bool at_end) {
				const V3 f = facing(*line, i, at_end);
				return Corner{ { x, (*line)[k][0], (*line)[k][1] }, { 0, way * f.y, way * f.z } };
			};
			tri(o, v(-h, i, false), v(h, i, false), v(h, j, true));
			tri(o, v(-h, i, false), v(h, j, true), v(-h, j, true));
		}
	}
	return o;
}

static Line circle(int n, float r) {
	Line o;
	for (int i = 0; i < n; i++)
		o.push_back({ cosf(2 * PI * float(i) / float(n)) * r, sinf(2 * PI * float(i) / float(n)) * r });
	return o;
}
static Line teeth(int n, float r, float deep) {
	Line o;
	for (int i = 0; i < n * 4; i++) {
		const float a = 2 * PI * float(i) / float(n * 4), q = r + (i % 4 < 2 ? deep : -deep);
		o.push_back({ cosf(a) * q, sinf(a) * q });
	}
	return o;
}
static Line box(float y, float z) { return { { -y, -z }, { y, -z }, { y, z }, { -y, z } }; }

// The middle of a rotor goes round once with the shaft, and the rotor itself turns a third of that. So each of
// its tips draws this outline of the housing. `more` metres is straight away from it, to the outside.
RotaryView::Point RotaryView::wall(float a, float more) const {
	const float dy = -3 * E * sinf(3 * a) - R * sinf(a), dz = 3 * E * cosf(3 * a) + R * cosf(a), along = hypotf(dy, dz);
	return { E * cosf(3 * a) + R * cosf(a) + more * dz / along, E * sinf(3 * a) + R * sinf(a) - more * dy / along };
}

// The side of a rotor is nearly a piece of a circle, which just misses the wall when the room is smallest.
float RotaryView::flank(float share, float less) const {
	const float a = (share - .5f) * 120 * RAD, top = R - 2 * E - .0008f, back = (R * R - top * top) / (2 * top - R);
	return sqrtf((top + back) * (top + back) - back * back * sinf(a) * sinf(a)) - back * cosf(a) - less;
}

RotaryView::RotaryView(const EngineSpec &spec) :
		count(spec.block.rotors), R(float(spec.block.rotor_radius)), E(float(spec.block.eccentricity)), W(float(spec.block.rotor_width)), pitch(W * 1.625f), ports(spec.valves) {
	if (!(R > 0 && E > 0 && W > 0)) // From a recipe that doesn't say. Mazda's all look like this.
		R = .105f, E = .015f, W = .08f, pitch = W * 1.625f;
	const float end = W * .56f;
	first = middle(0) - W / 2 - end, last = middle(count - 1) + W / 2 + end;
	span = std::max(last - first + W * 1.4f, 2.5f * (R + E));
	mid = (first + last) / 2 - W * .05f;
	at.resize(spec.block.fires.size());
	float now = 0;
	for (size_t i = 0; i < at.size(); i++) {
		at[size_t(spec.block.fires[i])] = now;
		now += spec.block.gaps.empty() ? 720 / float(at.size()) : float(spec.block.gaps[i]);
	}

	auto rotor = [&](float less) {
		Line o;
		for (int k = 0; k < 3; k++)
			for (int i = 0; i < 40; i++) {
				const float a = (float(k) * 120 + 3 * float(i)) * RAD, r = flank(float(i) / 40, less);
				o.push_back({ cosf(a) * r, sinf(a) * r });
			}
		return o;
	};
	shapes.resize(ROOMS + size_t(3 * count));
	// The rotor: a hollow triangle with a hub, ribs from there to the tips, and inside it a ring of teeth that
	// rolls on a fixed gear. The ring has three teeth for every two of the gear, which is what makes it turn at
	// a third of the speed.
	const float hub = R * .39f, wide = W * .985f;
	Shape &shell = shapes[SHELL];
	shell = plate(rotor(0), rotor(R * .11f), wide);
	add(shell, plate(rotor(R * .11f), circle(120, hub), wide * .3f));
	add(shell, plate(circle(120, hub * 1.12f), circle(120, hub), wide * .62f));
	for (int k = 0; k < 3; k++) {
		const M4 tip = turn_x(120 * float(k) * RAD);
		for (float s : { -.16f, .16f })
			add(shell, put(slab(box(R * .23f, R * .014f), wide * .9f), tip * move(0, R * .66f, s * R)));
		add(shapes[SEALS], put(slab(box(.004f, .0015f), W * .995f), tip * move(0, R - .0035f, 0)));
		// The hollow in each side, where the mixture burns.
		for (int i = -12; i < 12; i++) {
			auto corner = [&](int j, float s) {
				const float a = (60 + 120 * float(k) + 1.6f * float(j)) * RAD, r = flank(.5f + 1.6f * float(j) / 120, -.0004f);
				return Corner{ { s * W * .27f * sqrtf(1 - powf(float(j) / 12, 4)), cosf(a) * r, sinf(a) * r }, { 0, cosf(a), sinf(a) } };
			};
			tri(shapes[BOWL], corner(i, -1), corner(i, 1), corner(i + 1, 1));
			tri(shapes[BOWL], corner(i, -1), corner(i + 1, 1), corner(i + 1, -1));
		}
	}
	shapes[LINE] = plate(rotor(R * .035f), rotor(R * .05f), wide * 1.004f);
	shapes[LOBE] = along(rod(hub * .98f, W * .62f, 48), W * .62f);
	shapes[MAIN] = along(rod(1, 1, 36), 1);
	shapes[GEAR] = plate(teeth(34, 2 * E - .0008f, .0014f), circle(136, 1.5f * E), W * .16f);
	shapes[TRACK] = plate(circle(204, 3 * E + .006f), teeth(51, 3 * E + .0008f, .0014f), W * .16f);

	const float wheel = R * 1.32f, b = W * .75f;
	Line rim;
	for (int i = 0; i < 180; i++) {
		const float a = 2 * PI * float(i) / 180, r = wheel * (i % 2 ? 1 : .975f);
		rim.push_back({ cosf(a) * r, sinf(a) * r });
	}
	shapes[WHEEL] = slab(rim, W * .13f);
	add(shapes[WHEEL], put(along(ring(wheel * .55f, wheel * .9f, W * .2f), W * .2f), move(W * .07f, 0, 0)));
	for (int i = 0; i < 8; i++)
		add(shapes[WHEEL], put(along(rod(W * .06f, W * .2f, 6), W * .2f), turn_x(PI * float(i) / 4) * move(W * .06f, wheel * .3f, 0)));
	shapes[PULLEY] = along(lathe({ { 0, 0 }, { b * .8f, 0 }, { b * .74f, b * .08f }, { b * .8f, b * .16f }, { b * .74f, b * .24f }, { b * .8f, b * .32f }, { 0, b * .32f } }, 48), b * .32f);

	// Of a housing only the edges are metal and the rest is glass, and the heavy irons between them are left out,
	// or they would hide the rotors.
	Line inside, outside;
	for (int i = 0; i < 120; i++) {
		inside.push_back(wall(2 * PI * float(i) / 120));
		outside.push_back(wall(2 * PI * float(i) / 120, R * .2f));
	}
	shapes[FRAME] = plate(outside, inside, W * .05f);
	shapes[WALL] = plate(outside, inside, W);
	Shape plug = rod(W * .055f, R * .34f, 16);
	add(plug, put(rod(W * .1f, R * .1f, 6), move(0, R * .1f, 0)));
	add(plug, put(rod(W * .075f, R * .2f, 16), move(0, R * .2f, 0)));
	shapes[PLUG] = put(plug, turn_x(PI / 2));
	shapes[PORT] = put(lathe({ { W * .2f, 0 }, { W * .2f, R * .5f }, { W * .235f, R * .5f }, { W * .235f, 0 }, { W * .2f, 0 } }, 32), turn_x(-PI / 2));
	for (int i = 0; i < 3 * count; i++)
		fill(shapes[ROOMS + size_t(i)], 0, i % 3);
}

// The gas in one room, which changes its shape all the time: a strip between a side of the rotor and the wall.
void RotaryView::fill(Shape &room, float shaft, int side) const {
	constexpr int STEPS = 28;
	const float turn = shaft / 3 + 120 * float(side) * RAD, cy = E * cosf(shaft), cz = E * sinf(shaft), h = W * .47f;
	Line low, high;
	for (int i = 0; i <= STEPS; i++) {
		const float share = std::clamp(float(i) / STEPS, .004f, .996f), a = turn + 120 * share * RAD, r = flank(share);
		low.push_back({ cy + cosf(a) * r, cz + sinf(a) * r });
		high.push_back(wall(a, -.0004f));
	}
	room.clear();
	for (size_t i = 0; i < STEPS; i++) {
		for (float s : { -1.0f, 1.0f }) {
			auto v = [&](const Point &p) { return Corner{ { s * h, p[0], p[1] }, { s, 0, 0 } }; };
			tri(room, v(low[i]), v(low[i + 1]), v(high[i + 1]));
			tri(room, v(low[i]), v(high[i + 1]), v(high[i]));
		}
		for (const Line *line : { &high, &low }) {
			const Point &p = (*line)[i], &q = (*line)[i + 1];
			const float along = std::max(hypotf(p[0], p[1]), 1e-9f);
			auto v = [&](float x, const Point &c) { return Corner{ { x, c[0], c[1] }, { 0, p[0] / along, p[1] / along } }; };
			tri(room, v(-h, p), v(h, p), v(h, q));
			tri(room, v(-h, p), v(h, q), v(-h, q));
		}
	}
}

const std::vector<RotaryView::Drawn> &RotaryView::draw(double crank, const std::function<float(float)> &pressure) {
	list.clear();
	const M4 spin = turn_x(float(fmod(crank * 1.5, 360)) * RAD);
	list.push_back({ WHEEL, move(last + W * .16f, 0, 0) * spin, STEEL });
	list.push_back({ PULLEY, move(first - W * .24f, 0, 0) * spin, IRON });
	list.push_back({ MAIN, move((first + last) / 2, 0, 0) * size(last - first + W * .5f, E * 1.45f, E * 1.45f), STEEL });
	auto open = [](float deg, double from, double until) {
		const double since = fmod(deg - from + 1440, 720);
		return since < until - from;
	};
	for (int i = 0; i < count; i++) {
		// Of two rotors one is half a turn ahead of the other.
		const float mine = float(fmod(crank - at[size_t(3 * i)] + 720, 720)), turn = mine * 1.5f * RAD + PI / 2, x = middle(i);
		const M4 centre = move(x, E * cosf(turn), E * sinf(turn)), body = centre * turn_x(turn / 3);
		list.push_back({ LOBE, centre * turn_x(turn), STEEL });
		list.push_back({ SHELL, body, FORGED });
		list.push_back({ BOWL, body, IRON });
		list.push_back({ LINE, body, STEEL });
		list.push_back({ SEALS, body, RINGED });
		list.push_back({ TRACK, body * move(-W * .42f, 0, 0), CAM });
		list.push_back({ GEAR, move(x - W * .42f, 0, 0), STEEL });
		for (float s : { -1.0f, 1.0f })
			list.push_back({ FRAME, move(x + s * W * .475f, 0, 0), ALLOY });
		list.push_back({ WALL, move(x, 0, 0), GLASS, {}, .03f });
		// Two plugs one above the other, and across from them the ports: the intake is in the iron beside the
		// rotor, the exhaust in the housing below it.
		for (float y : { -.2f, .2f })
			list.push_back({ PLUG, move(x, y * R, wall(PI / 2)[1] - .001f + R * .02f), ALLOY });
		const Point out = wall(220 * RAD);
		list.push_back({ PORT, move(x, out[0], out[1]) * turn_x(-.5f), OUTLET });
		list.push_back({ MAIN, move(x + W * .5f, R * .42f, -R * .62f) * turn_x(.35f) * size(W * .02f, R * .3f, R * .17f), INLET });
		for (int k = 0; k < 3; k++) {
			// It fires when the middle of the first side is at the plugs, a quarter turn from the top.
			const float deg = fmodf(mine + 240 * float(k), 720), p = pressure(deg);
			const size_t room = ROOMS + size_t(3 * i + k);
			fill(shapes[room], turn, k);
			// Blue for fresh air, orange while it burns, brown on its way out.
			const float hot = std::min(1.0f, sqrtf(std::max(0.0f, p - 1.5e5f) / 4e6f));
			const V3 glow = deg < 100 || deg > 700 ? V3{ 1.6f * hot, .62f * hot * hot + .1f * hot, .08f * hot }
				: open(deg, ports.intake_opens, ports.intake_closes) ? V3{ .02f, .07f, .22f }
				: open(deg, ports.exhaust_opens, ports.exhaust_closes) ? V3{ .2f, .09f, .05f } : V3{ .05f * hot + .01f, .05f * hot + .02f, .12f * hot + .05f };
			list.push_back({ room, move(x, 0, 0), GAS, glow, .02f, true });
		}
	}
	return list;
}

} // namespace ngen
