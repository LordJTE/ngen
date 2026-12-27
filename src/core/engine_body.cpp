#include "core/engine_body.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <string>

namespace ngen {

static EngineLayout rows_of(const EngineSpec &spec) {
	EngineLayout o;
	if (spec.block.two_stroke)
		o.valves = spec.block.crankcase > 0 ? 0 : 4, o.all_out = o.valves > 0;
	const int count = spec.cylinders();
	const std::string &name = spec.name;
	if (spec.block.rotors > 0) { // Its "cylinders" are the sides of the rotors.
		o.bank.assign(size_t(count), 0);
		return o;
	}
	auto split = [&](std::vector<float> banks, auto which) {
		o.banks = std::move(banks);
		for (int i = 0; i < count; i++)
			o.bank.push_back(which(i));
	};
	if (spec.block.star) {
		// The pin of the crank has to point at each cylinder when it fires. An even number is two rows, with
		// pins across from each other.
		o.banks.assign(size_t(count), 0);
		for (int i = 0; i < count; i++) {
			float to = 360 - 720.0f * float(i) / float(count) + (count % 2 == 0 && i % 2 ? 180.0f : 0.0f);
			to = std::fmod(to + 720, 360.0f);
			o.banks[size_t(spec.block.fires[size_t(i)])] = to > 180 ? to - 360 : to;
			o.bank.push_back(i);
		}
		o.star = true, o.valves = 2;
		return o;
	}
	if (spec.block.vee >= 0) { // One that somebody made on their own.
		const float half = float(spec.block.vee) / 2;
		half > 0 ? split({ -half, half }, [](int i) { return i % 2; }) : o.bank.assign(size_t(count), 0);
		return o;
	}
	if (name == "subaru_impreza_wrx")
		split({ -90, 90 }, [](int i) { return i % 2; });
	else if (name == "lancia_stratos")
		split({ 32.5f, -32.5f }, [&](int i) { return int(i >= count / 2); }), o.valves = 2;
	else if (name == "red_bull_rb1")
		split({ 45, -45 }, [&](int i) { return int(i >= count / 2); });
	else if (name == "boss")
		split({ -45, 45 }, [](int i) { return i % 2; }), o.valves = 2, o.single = true;
	else if (name == "dodge_charger_440") // The odd ones are on the left of the car.
		split({ 45, -45 }, [](int i) { return i % 2; }), o.valves = 2, o.single = true;
	else
		o.bank.assign(size_t(count), 0);
	if (name == "volvo_240_turbo" || name == "porsche_944" || name == "gunk" || name == "mini_cooper_s")
		o.valves = 2, o.single = true;
	for (const char *each : { "lancia_delta_integrale", "nissan_primera", "nissan_laurel_c33", "mitsubishi_lancer_evo", "toyota_celica_gt_four", "toyota_mr2_turbo", "nissan_200sx" })
		o.mirrored = o.mirrored || name == each;
	// These lean towards their exhaust.
	if (name == "volvo_240_turbo")
		o.banks = { -15 };
	if (name == "mercedes_c180_kompressor")
		o.banks = { -15 };
	if (name == "porsche_944")
		o.banks = { -30 };
	if (name == "jeep_willys")
		o.valves = 2, o.side = true;
	return o;
}

EngineLayout layout_of(const EngineSpec &spec) {
	EngineLayout o = rows_of(spec);
	const bool vee = o.banks.size() > 1;
	// Cylinders that lean apart can stand closer together.
	const float lean = float(spec.block.stagger);
	o.pitch = lean > 0 ? .98f : vee ? 1.18f : 1.14f;
	std::vector<int> places(o.banks.size(), 0);
	float low = 1e9f, high = -1e9f;
	for (size_t i = 0; i < o.bank.size(); i++) {
		const int place = places[size_t(o.bank[i])]++;
		o.lean.push_back(place % 2 ? lean : -lean);
		// Two rods share a pin in a V, side by side. In a star with two rows, every second cylinder is behind.
		const int fires = o.star ? int(std::find(spec.block.fires.begin(), spec.block.fires.end(), int(i)) - spec.block.fires.begin()) : 0;
		o.x.push_back(o.star ? (o.bank.size() % 2 ? 0 : float(fires % 2) * 1.35f) : float(place) * o.pitch + (vee ? (o.bank[i] ? 1 : -1) * (.1f + .11f * .12f) : 0));
		low = std::min(low, o.x.back()), high = std::max(high, o.x.back());
	}
	for (float &each : o.x)
		each -= (low + high) / 2;
	return o;
}

namespace {

constexpr float PI = 3.14159265358979f, RAD = PI / 180;

struct V3 {
	float x = 0, y = 0, z = 0;
	V3 operator+(V3 b) const { return { x + b.x, y + b.y, z + b.z }; }
	V3 operator-(V3 b) const { return { x - b.x, y - b.y, z - b.z }; }
	V3 operator*(float s) const { return { x * s, y * s, z * s }; }
};
float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 cross(V3 a, V3 b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
V3 unit(V3 a) { return a * (1 / std::max(sqrtf(dot(a, a)), 1e-9f)); }

// Where something is and how it is turned: three axes and a place.
struct Place {
	V3 x{ 1, 0, 0 }, y{ 0, 1, 0 }, z{ 0, 0, 1 }, at;
	V3 turn(V3 v) const { return x * v.x + y * v.y + z * v.z; }
	V3 operator*(V3 v) const { return turn(v) + at; }
	Place operator*(const Place &b) const { return { turn(b.x), turn(b.y), turn(b.z), *this * b.at }; }
};
Place leaning(float a) { return { { 1, 0, 0 }, { 0, cosf(a), sinf(a) }, { 0, -sinf(a), cosf(a) }, {} }; }
// Y goes from one point towards another.
Place towards(V3 from, V3 to) {
	const V3 y = unit(to - from), x = unit(cross(y, fabsf(y.z) < .9f ? V3{ 0, 0, 1 } : V3{ 1, 0, 0 }));
	return { x, y, cross(x, y), from };
}

struct Corner {
	V3 at, faces;
};
using Shape = std::vector<Corner>;
using Line = std::vector<std::array<float, 2>>;

struct Paint {
	float r, g, b, rough, metal, grain;
	bool operator<(const Paint &o) const { return std::array{ r, g, b, rough, metal, grain } < std::array{ o.r, o.g, o.b, o.rough, o.metal, o.grain }; }
};
constexpr Paint CAST{ .60f, .61f, .63f, .55f, .85f, .5f }, DARK_CAST{ .33f, .34f, .36f, .6f, .8f, .5f }, IRON{ .10f, .10f, .105f, .75f, .4f, .6f }, STEEL{ .56f, .57f, .6f, .3f, 1, 0 },
	BOLT{ .5f, .48f, .42f, .35f, 1, 0 }, HOT_IRON{ .24f, .155f, .11f, .8f, .45f, .8f }, HOT_STEEL{ .52f, .42f, .33f, .35f, 1, .1f }, SHIELD{ .55f, .55f, .54f, .45f, 1, .3f },
	RUBBER{ .018f, .018f, .02f, .7f, 0, .15f }, PLASTIC{ .03f, .03f, .034f, .55f, 0, .25f }, CRACKLE{ .025f, .025f, .028f, .6f, 0, 1 }, ALLOY{ .83f, .84f, .86f, .3f, 1, 0 },
	HOLLOW{ .008f, .008f, .009f, .95f, 0, 0 }, BRASS{ .72f, .52f, .24f, .35f, 1, 0 }, WHITE{ .8f, .8f, .78f, .5f, 0, 0 }, RED{ .55f, .02f, .02f, .4f, 0, 0 };

// --- Shapes
void tri(Shape &o, const Corner &a, const Corner &b, const Corner &c) { o.insert(o.end(), { a, b, c }); }

// A flat outline of y and z from one x to another, with its edges broken by bevel. All of the outline has
// to be in sight of its middle. Shallow corners are rounded, and sharp ones stay sharp.
Shape prism(Line line, float x0, float x1, float bevel, std::array<float, 2> middle) {
	float area = 0;
	const size_t n = line.size();
	for (size_t i = 0; i < n; i++)
		area += line[i][0] * line[(i + 1) % n][1] - line[(i + 1) % n][0] * line[i][1];
	if (area < 0)
		std::reverse(line.begin(), line.end());
	std::vector<V3> edge(n);
	for (size_t i = 0; i < n; i++) {
		const auto &a = line[i], &b = line[(i + 1) % n];
		edge[i] = unit({ 0, b[1] - a[1], -(b[0] - a[0]) });
	}
	// How far a corner moves in, so that each edge moves in by one bevel.
	auto inner = [&](size_t i) {
		const V3 a = edge[(i + n - 1) % n], b = edge[i], m = unit(a + b);
		const float in = bevel / std::max(dot(m, b), .5f);
		return std::array{ line[i][0] - m.y * in, line[i][1] - m.z * in };
	};
	auto facing = [&](size_t i, bool end) { // At the start or the end of edge i.
		const V3 a = edge[i], b = edge[end ? (i + 1) % n : (i + n - 1) % n];
		return dot(a, b) > .72f ? unit(a + b) : a;
	};
	Shape o;
	for (size_t i = 0; i < n; i++) {
		const size_t k = (i + 1) % n;
		const V3 f = facing(i, false), g = facing(i, true);
		const auto pi = inner(i), pk = inner(k);
		const V3 a{ x0 + bevel, line[i][0], line[i][1] }, b{ x1 - bevel, line[i][0], line[i][1] }, c{ x1 - bevel, line[k][0], line[k][1] }, d{ x0 + bevel, line[k][0], line[k][1] };
		tri(o, { a, f }, { b, f }, { c, g });
		tri(o, { a, f }, { c, g }, { d, g });
		for (float s : { -1.0f, 1.0f }) {
			const float x = s < 0 ? x0 : x1;
			const V3 e{ x, pi[0], pi[1] }, h{ x, pk[0], pk[1] }, m{ x, middle[0], middle[1] }, out{ s, 0, 0 };
			if (bevel > 0) {
				const V3 p = s < 0 ? a : b, q = s < 0 ? d : c, u = unit(f + out), w = unit(g + out);
				tri(o, { p, u }, { e, u }, { h, w });
				tri(o, { p, u }, { h, w }, { q, w });
			}
			tri(o, { e, out }, { h, out }, { m, out });
		}
	}
	return o;
}

// Turns an outline of radius and height around Y.
Shape lathe(const Line &line, int parts = 28) {
	Shape o;
	for (size_t i = 0; i + 1 < line.size(); i++) {
		const float r0 = line[i][0], y0 = line[i][1], r1 = line[i + 1][0], y1 = line[i + 1][1];
		const float along = std::max(hypotf(r1 - r0, y1 - y0), 1e-9f), nr = (y1 - y0) / along, ny = -(r1 - r0) / along;
		auto v = [&](float a, float r, float y) { return Corner{ { r * cosf(a), y, r * sinf(a) }, { nr * cosf(a), ny, nr * sinf(a) } }; };
		for (int k = 0; k < parts; k++) {
			const float a = 2 * PI * k / parts, b = 2 * PI * (k + 1) / parts;
			tri(o, v(a, r0, y0), v(a, r1, y1), v(b, r1, y1));
			tri(o, v(a, r0, y0), v(b, r1, y1), v(b, r0, y0));
		}
	}
	return o;
}

struct Knot {
	V3 at;
	float r;
};
// A round pipe through all of the points, thick as they say.
Shape hose(const std::vector<Knot> &through, int sides = 14, int steps = 7) {
	std::vector<Knot> way;
	const int n = int(through.size());
	auto knot = [&](int i) { return through[size_t(std::clamp(i, 0, n - 1))]; };
	for (int i = 0; i + 1 < n; i++)
		for (int k = 0; k < steps; k++) {
			const float t = float(k) / steps, t2 = t * t, t3 = t2 * t;
			const Knot a = knot(i - 1), b = knot(i), c = knot(i + 1), d = knot(i + 2);
			const V3 p = (b.at * 2 + (c.at - a.at) * t + (a.at * 2 - b.at * 5 + c.at * 4 - d.at) * t2 + (b.at * 3 - a.at - c.at * 3 + d.at) * t3) * .5f;
			way.push_back({ p, b.r + (c.r - b.r) * t });
		}
	way.push_back(through.back());
	Shape o;
	V3 side{};
	std::vector<Corner> last;
	for (size_t i = 0; i < way.size(); i++) {
		const V3 ahead = unit(way[std::min(i + 1, way.size() - 1)].at - way[i ? i - 1 : 0].at);
		if (!i)
			side = towards({}, ahead).x;
		side = unit(side - ahead * dot(side, ahead));
		const V3 other = cross(ahead, side);
		std::vector<Corner> ring;
		for (int k = 0; k <= sides; k++) {
			const float a = 2 * PI * k / sides;
			const V3 out = side * cosf(a) + other * sinf(a);
			ring.push_back({ way[i].at + out * way[i].r, out });
		}
		for (size_t k = 0; k + 1 < ring.size(); k++) {
			if (i) {
				tri(o, last[k], ring[k], ring[k + 1]);
				tri(o, last[k], ring[k + 1], last[k + 1]);
			}
			if (!i || i + 1 == way.size()) {
				const V3 out = ahead * (i ? 1.0f : -1.0f);
				tri(o, { ring[k].at, out }, { ring[k + 1].at, out }, { way[i].at, out });
			}
		}
		last = ring;
	}
	return o;
}

// Capitals and digits as strokes on a grid of 4 by 6, two digits for each point.
const char *strokes(char c) {
	static const std::map<char, const char *> all = {
		{ 'A', "00 26 40|12 32" }, { 'B', "00 06 36 45 44 33 03|33 42 41 30 00" }, { 'C', "45 36 16 05 01 10 30 41" }, { 'D', "00 06 26 44 42 20 00" }, { 'E', "46 06 00 40|03 33" },
		{ 'F', "46 06 00|03 33" }, { 'G', "45 36 16 05 01 10 30 41 43 23" }, { 'H', "00 06|40 46|03 43" }, { 'I', "20 26" }, { 'K', "00 06|46 03 40" }, { 'L', "06 00 40" }, { 'M', "00 06 22 46 40" }, { 'N', "00 06 40 46" },
		{ 'O', "10 01 05 16 36 45 41 30 10" }, { 'P', "00 06 36 45 44 33 03" }, { 'R', "00 06 36 45 44 33 03|23 40" }, { 'S', "45 36 16 05 04 13 33 42 41 30 10 01" }, { 'T', "06 46|26 20" },
		{ 'U', "06 01 10 30 41 46" }, { 'V', "06 20 46" }, { 'W', "06 10 24 30 46" }, { 'Y', "06 23 46|23 20" }, { '0', "10 01 05 16 36 45 41 30 10" }, { '1', "15 26 20" },
		{ '2', "05 16 36 45 44 00 40" }, { '4', "30 36 02 42" }, { '6', "45 36 16 05 01 10 30 41 42 33 13 02" }, { '-', "13 33" },
	};
	const auto found = all.find(c);
	return found == all.end() ? "" : found->second;
}

// --- The maker
struct Maker {
	const EngineSpec &spec;
	EngineBody body;
	Place here; // Everything is made in here.
	std::map<std::pair<Paint, std::array<float, 3>>, size_t> known;
	std::array<float, 3> spin{}; // Turns, y and z of what is being made.

	// The same measures as the moving parts have, see engine3d.js.
	bool vee;
	float B, R, L, D, pitch, first, last, swing;
	std::vector<float> x; // Of each cylinder.

	explicit Maker(const EngineSpec &of) : spec(of) {
		body.layout = layout_of(of);
		if (of.block.rotors > 0) {
			// Everything of a rotary is in units of 10 cm, from the middle of its shaft.
			const float wide = float(of.block.rotor_width);
			vee = false, B = .1f, R = L = D = swing = 0, pitch = wide * 1.625f;
			last = pitch * float(of.block.rotors - 1) / 2 + wide * 1.06f, first = -last;
			body.pulley_x = first - .042f;
			return;
		}
		vee = body.layout.banks.size() > 1;
		B = float(of.block.bore), R = float(of.block.stroke) / 2, L = float(of.block.stroke * of.block.rod_ratio);
		D = R + L + B * .352f;
		pitch = B * body.layout.pitch;
		for (float each : body.layout.x)
			x.push_back(each * B);
		first = *std::min_element(x.begin(), x.end()) - pitch * .5f, last = *std::max_element(x.begin(), x.end()) + pitch * .5f;
		swing = R + 1.55f * std::max(B * .24f, R * .35f); // How far the big ends reach.
		body.pulley_x = first - B * .42f;
	}

	void add(const Shape &shape, const Paint &p) {
		const auto [found, fresh] = known.try_emplace({ p, spin }, body.parts.size());
		if (fresh) {
			body.parts.emplace_back();
			BodyPart &n = body.parts.back();
			n.colour = { p.r, p.g, p.b }, n.rough = p.rough, n.metal = p.metal, n.grain = p.grain, n.turns = spin[0], n.y = spin[1], n.z = spin[2];
		}
		std::vector<float> &to = body.parts[found->second].corners;
		for (const Corner &c : shape) {
			const V3 a = here * c.at, f = here.turn(c.faces);
			to.insert(to.end(), { a.x, a.y - spin[1], a.z - spin[2], f.x, f.y, f.z });
		}
	}
	template <class Work>
	void in(const Place &place, Work work) {
		const Place before = here;
		here = here * place;
		work();
		here = before;
	}

	// --- Simple pieces. Everything below is in bores, from the crank, and with y from the top of the block
	// where it is called up.
	void slab(const Paint &p, Line line, float x0, float x1, float bevel, std::array<float, 2> middle) {
		for (auto &each : line)
			each = { each[0] * B, each[1] * B };
		add(prism(line, x0 * B, x1 * B, bevel * B, { middle[0] * B, middle[1] * B }), p);
	}
	void box(const Paint &p, float x0, float x1, float y0, float y1, float z0, float z1, float round = .05f, float bevel = .03f) {
		if (z0 > z1)
			std::swap(z0, z1);
		Line o;
		round = std::min({ round, (y1 - y0) * .49f, (z1 - z0) * .49f });
		for (int k = 0; k < 4; k++)
			for (int i = 0; i <= 4; i++) {
				const float a = PI / 2 * (k + i / 4.0f);
				o.push_back({ (k == 0 || k == 3 ? y1 - round : y0 + round) + cosf(a) * round, (k < 2 ? z1 - round : z0 + round) + sinf(a) * round });
			}
		slab(p, o, x0, x1, std::min(bevel, round * .9f + .001f), { (y0 + y1) / 2, (z0 + z1) / 2 });
	}
	// Turned on a lathe: radius and height, from a point towards another.
	void turned(const Paint &p, V3 from, V3 to, Line line, int parts = 28) {
		for (auto &each : line)
			each = { each[0] * B, each[1] * B };
		in(towards(from * B, to * B), [&] { add(lathe(line, parts), p); });
	}
	void can(const Paint &p, V3 from, V3 to, float r, float bevel = .02f, int parts = 28) {
		const float tall = sqrtf(dot(to - from, to - from));
		turned(p, from, to, { { 0, 0 }, { r - bevel, 0 }, { r, bevel }, { r, tall - bevel }, { r - bevel, tall }, { 0, tall } }, parts);
	}
	void bolt(V3 at, V3 out, float r = .05f, const Paint &p = BOLT) { can(p, at - out * .02f, at + out * (r * 1.2f), r, r * .2f, 6); }
	void pipe(const Paint &p, std::vector<Knot> way, int sides = 14) {
		// A wide one is dark inside, where its end is in the open.
		for (const auto &[end, next] : { std::pair{ way.front(), way[1] }, std::pair{ way.back(), way[way.size() - 2] } })
			if (end.r > .15f) {
				const V3 out = unit(end.at - next.at);
				turned(HOLLOW, end.at - out * .01f, end.at + out, { { end.r * .84f, 0 }, { end.r * .84f, .016f }, { 0, .013f } }, 20);
			}
		for (Knot &k : way)
			k = { k.at * B, k.r * B };
		add(hose(way, sides), p);
	}
	// A rubber hose between two pipes, with its clamps.
	void clamp(V3 at, V3 along, float r) {
		can(RUBBER, at - unit(along) * .16f, at + unit(along) * .16f, r * 1.1f);
		for (float s : { -.11f, .08f })
			can(STEEL, at + unit(along) * s, at + unit(along) * (s + .035f), r * 1.14f, .005f);
	}
	// Raised letters around a middle. right is where the text goes, and up is the top of the letters.
	void text(const Paint &p, const std::string &say, V3 middle, V3 right, V3 up, float tall, float bold = .15f) {
		const float unit_ = tall / 6, wide = unit_ * (6 * float(say.size()) - 2);
		const V3 out = cross(right, up);
		if (body.layout.mirrored) // The letters stay readable.
			right = right * -1;
		for (size_t i = 0; i < say.size(); i++) {
			const V3 corner = middle + right * (unit_ * 6 * float(i) - wide / 2) - up * (tall / 2);
			V3 before{};
			bool drawing = false;
			for (const char *c = strokes(say[i]); *c;) {
				if (*c == '|' || *c == ' ') {
					drawing = drawing && *c == ' ';
					c++;
					continue;
				}
				const V3 now = corner + right * (unit_ * float(c[0] - '0')) + up * (unit_ * float(c[1] - '0'));
				if (drawing) {
					const V3 way = unit(now - before), reach = way * (tall * bold * .5f);
					in({ way, out, cross(way, out), (before + now) * (.5f * B) }, [&] {
						const float half = sqrtf(dot(now - before + reach * 2, now - before + reach * 2)) / 2;
						box(p, -half, half, -.02f, .03f, -tall * bold / 2, tall * bold / 2, .008f, .008f);
					});
				}
				before = now, drawing = true;
				c += 2;
			}
		}
	}
	// A pulley or something else that turns, and a belt around some of them.
	template <class Work>
	void turning(float turns, float y, float z, Work work) {
		const V3 at = here * V3{ 0, y * B, z * B };
		spin = { turns, at.y, at.z };
		work();
		spin = {};
	}
	struct Wheel {
		float y, z, r;
	};
	void pulley(Wheel w, float at, float wide, float turns, const Paint &p = STEEL) {
		turning(turns, w.y, w.z, [&] {
			turned(p, { at - wide / 2, w.y, w.z }, { at + wide / 2, w.y, w.z },
				{ { 0, wide * .3f }, { w.r * .55f, wide * .3f }, { w.r * .7f, 0 }, { w.r * 1.06f, 0 }, { w.r * .97f, wide * .2f }, { w.r * .97f, wide * .8f }, { w.r * 1.06f, wide }, { 0, wide } }, 32);
			for (int i = 0; i < 4; i++) {
				const float a = PI / 2 * i;
				bolt({ at - wide * .2f, w.y + cosf(a) * w.r * .33f, w.z + sinf(a) * w.r * .33f }, { -1, 0, 0 }, .035f);
			}
		});
	}
	void belt(const std::vector<Wheel> &wheels, float at, float wide, const Paint &p = RUBBER) {
		// The outline that a rubber band around all of them has.
		Line all, hull;
		for (const Wheel &w : wheels)
			for (int i = 0; i < 40; i++)
				all.push_back({ w.y + cosf(2 * PI * i / 40) * w.r, w.z + sinf(2 * PI * i / 40) * w.r });
		std::sort(all.begin(), all.end());
		auto turn = [](const auto &a, const auto &b, const auto &c) { return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]); };
		for (int way = 0; way < 2; way++) {
			const size_t from = hull.size();
			for (const auto &q : all) {
				while (hull.size() >= from + 2 && turn(hull[hull.size() - 2], hull.back(), q) <= 0)
					hull.pop_back();
				hull.push_back(q);
			}
			hull.pop_back();
			std::reverse(all.begin(), all.end());
		}
		Shape o;
		const float thick = .035f, x0 = (at - wide / 2) * B, x1 = (at + wide / 2) * B;
		for (size_t i = 0; i < hull.size(); i++) {
			const auto &a = hull[i], &b = hull[(i + 1) % hull.size()];
			const V3 out = unit({ 0, b[1] - a[1], -(b[0] - a[0]) });
			const V3 p0{ 0, a[0] * B, a[1] * B }, p1{ 0, b[0] * B, b[1] * B }, up = out * (thick * B);
			auto quad = [&](V3 q0, V3 q1, V3 q2, V3 q3, V3 f) {
				tri(o, { q0, f }, { q1, f }, { q2, f });
				tri(o, { q0, f }, { q2, f }, { q3, f });
			};
			const V3 l{ x0, 0, 0 }, r{ x1, 0, 0 };
			quad(p0 + up + l, p0 + up + r, p1 + up + r, p1 + up + l, out);
			quad(p0 + l, p0 + r, p1 + r, p1 + l, out * -1);
			quad(p0 + l, p0 + up + l, p1 + up + l, p1 + l, { -1, 0, 0 });
			quad(p0 + r, p0 + up + r, p1 + up + r, p1 + r, { 1, 0, 0 });
		}
		add(o, p);
	}

	// --- Pieces of engines
	float d() const { return D / B; }
	float from() const { return first / B; }
	float to() const { return last / B; }
	float at(size_t i) const { return x[i] / B; }
	size_t count() const { return x.size(); }
	float cam_y() const { return d() + (body.layout.single ? 1.217f : body.layout.valves == 4 ? 1.164f : 1.114f); }
	float cam_z() const { return body.layout.single ? 0 : body.layout.valves == 4 ? .55f : .724f; }
	float half_head() const { return body.layout.single ? .64f : body.layout.valves == 4 ? .84f : 1.0f; }

	// The block of an engine in line, its oil pan and the edge between them.
	void block(const Paint &p, const Paint &pan, float sump_from = .45f) {
		const float w = std::max(swing / B + .05f, .62f), y = d(), knee = std::min(w * .8f, y * .45f), f = from(), t = to(), long_ = t - f;
		slab(p, { { -.3f, -w }, { knee, -w }, { std::min(knee + .3f, y * .7f), -.57f }, { y, -.57f }, { y, .57f }, { std::min(knee + .3f, y * .7f), .57f }, { knee, w }, { -.3f, w } }, f, t, .03f, { y * .3f, 0 });
		for (size_t i = 0; i < count(); i++) {
			can(p, { at(i), std::min(knee + .1f, y * .5f), 0 }, { at(i), y - .1f, 0 }, .64f, .05f, 36);
			for (float s : { -1.0f, 1.0f })
				can(BOLT, { at(i), y - .62f, s * .6f }, { at(i), y - .62f, s * .66f }, .17f, .02f);
		}
		for (size_t i = 0; i <= count(); i++) // Ribs between the main bearings.
			for (float s : { -1.0f, 1.0f }) {
				const float q = std::clamp(f + long_ * i / count(), f + .06f, t - .06f);
				box(p, q - .035f, q + .035f, -.28f, knee + .12f, s * (w - .1f), s * (w + .05f), .02f, .01f);
			}
		box(p, f, t, y - .1f, y - .03f, -.72f, .72f, .02f, .01f);
		oil_pan(pan, w, sump_from);
	}
	void oil_pan(const Paint &pan, float w, float sump_from) {
		const float f = from(), t = to(), low = -(swing / B + .1f), split = f + (t - f) * sump_from;
		box(pan, f, t, -.37f, -.3f, -w - .07f, w + .07f, .02f, .01f);
		for (int i = 0; i <= 2 * int(count()); i++)
			for (float s : { -1.0f, 1.0f })
				bolt({ f + .08f + (t - f - .16f) * i / (2.0f * count()), -.36f, s * (w + .03f) }, { 0, -1, 0 }, .035f);
		slab(pan, { { -.36f, -w }, { -.36f, w }, { low + .15f, w * .92f }, { low, w * .75f }, { low, -w * .75f }, { low + .15f, -w * .92f } }, f + .02f, t - .02f, .04f, { (low - .36f) / 2, 0 });
		slab(pan, { { -.5f, -w * .9f }, { -.5f, w * .9f }, { low - .25f, w * .82f }, { low - .4f, w * .7f }, { low - .4f, -w * .7f }, { low - .25f, -w * .82f } }, split, t - .12f, .08f, { low * .8f, 0 });
		bolt({ split, low - .22f, 0 }, { -1, 0, 0 }, .08f);
	}
	void head(const Paint &p, float tall = .95f) {
		const float y = d(), h = half_head(), f = from(), t = to();
		box(RUBBER, f, t, y - .03f, y + .02f, -.7f, .7f, .01f, .005f);
		slab(p, { { y + .02f, -.7f }, { y + .5f, -.74f }, { y + tall - .1f, -h }, { y + tall, -h }, { y + tall, h }, { y + tall - .1f, h }, { y + .5f, .74f }, { y + .02f, .7f } }, f, t, .03f, { y + .5f, 0 });
	}
	// A cover over two camshafts, with a valley for the spark plugs.
	void twin_cover(const Paint &p, const Paint &valley, float low = .24f, float round = .26f) {
		const float y = cam_y(), z = cam_z(), f = from() + .03f, t = to() - .03f, base = d() + .94f;
		Line o{ { base, -(z + .29f) } };
		auto side = [&](float s) {
			Line half;
			for (int i = 0; i <= 10; i++) {
				const float a = PI * (.05f + .78f * i / 10);
				half.push_back({ y + .05f + sinf(a) * (round + .02f), s * (z + cosf(a) * .3f) });
			}
			half.push_back({ base + low, s * (z - .3f) });
			return half;
		};
		Line left = side(-1), right = side(1);
		o.insert(o.end(), left.begin(), left.end());
		o.insert(o.end(), right.rbegin(), right.rend());
		o.push_back({ base, z + .29f });
		slab(p, o, f, t, .05f, { base + .02f, 0 });
		box(p, f - .03f, t + .03f, base - .01f, base + .06f, -(z + .34f), z + .34f, .02f, .01f);
		if (z > .4f)
			box(valley, f + .12f, t - .12f, base + low - .05f, base + low + .1f, -(z - .3f), z - .3f, .04f, .03f);
		for (size_t i = 0; i <= count(); i++)
			for (float s : { -1.0f, 1.0f })
				bolt({ f + .05f + (t - f - .1f) * i / count(), base + .05f, s * (z + .315f) }, { 0, 1, 0 }, .035f);
	}
	// One flat cover over all of the head, with rounded shoulders.
	void broad_cover(const Paint &p, float top = 1.5f) {
		const float h = half_head() + .02f, base = d() + .94f, y = d() + top, f = from() + .03f, t = to() - .03f;
		slab(p, { { base, -h }, { y - .22f, -h + .01f }, { y - .07f, -h + .08f }, { y, -h + .24f }, { y, h - .24f }, { y - .07f, h - .08f }, { y - .22f, h - .01f }, { base, h } }, f, t, .07f, { base + .1f, 0 });
		box(p, f - .03f, t + .03f, base - .01f, base + .06f, -h - .05f, h + .05f, .02f, .01f);
		for (size_t i = 0; i <= count(); i++)
			for (float s : { -1.0f, 1.0f })
				bolt({ f + .05f + (t - f - .1f) * i / count(), base + .05f, s * (h + .025f) }, { 0, 1, 0 }, .035f);
	}
	// Over one camshaft.
	void slim_cover(const Paint &p, float wide = .4f, float f = 0, float t = 0) {
		const float base = d() + .94f, y = cam_y() + .36f;
		if (f == t)
			f = from() + .03f, t = to() - .03f;
		slab(p, { { base, -wide }, { y - .15f, -wide + .02f }, { y - .04f, -wide + .09f }, { y, -wide + .2f }, { y, wide - .2f }, { y - .04f, wide - .09f }, { y - .15f, wide - .02f }, { base, wide } }, f, t, .06f, { base + .1f, 0 });
		box(p, f - .03f, t + .03f, base - .01f, base + .05f, -wide - .06f, wide + .06f, .02f, .01f);
	}
	// The cover of the timing belt or chain, from the crank up to the camshafts.
	void timing(const Paint &p, float bottom = -.35f, float gear = .42f, float out = .24f) {
		const float y = cam_y(), z = cam_z(), f = from();
		Line o;
		for (int i = 0; i <= 8; i++) {
			const float a = PI * i / 8;
			o.push_back({ bottom + .4f - sinf(a) * .4f, -cosf(a) * .55f });
		}
		for (int i = 0; i <= 6; i++) {
			const float a = PI / 2 * i / 6;
			o.push_back({ y + sinf(a) * gear, z + cosf(a) * gear });
		}
		for (int i = 0; i <= 6; i++) {
			const float a = PI / 2 * (1 + i / 6.0f);
			o.push_back({ y + sinf(a) * gear, -z + cosf(a) * gear });
		}
		slab(p, o, f - out, f - .02f, .04f, { d() * .6f, 0 });
		box(p, f - out - .03f, f - .05f, d() + .3f, d() + .37f, -.72f, .72f, .02f, .01f); // Where it comes apart.
		for (float s : { -1.0f, 1.0f }) {
			bolt({ f - out, y - .5f, s * (z * .6f + .2f) }, { -1, 0, 0 }, .04f);
			bolt({ f - out, .2f, s * .42f }, { -1, 0, 0 }, .04f);
		}
	}
	// Alternator, water pump and the belt that turns them. s is the side that the alternator hangs on.
	void belts(float s, float y = .75f, float z = 1.15f, const Paint &p = CAST, bool pump = true) {
		const float at = body.pulley_x / B, f = from();
		std::vector<Wheel> wheels{ { 0, 0, .57f }, { y, s * z, .2f } };
		can(p, { at + .14f, y, s * z }, { at + .85f, y, s * z }, .42f, .07f, 32);
		can(DARK_CAST, { at + .28f, y, s * z }, { at + .7f, y, s * z }, .435f, .01f, 32);
		for (int i = 0; i < 10; i++) {
			const float a = 2 * PI * i / 10;
			box(PLASTIC, at + .12f, at + .2f, y + sinf(a) * .28f - .03f, y + sinf(a) * .28f + .03f, s * z + cosf(a) * .28f - .05f, s * z + cosf(a) * .28f + .05f, .01f, .01f);
		}
		box(p, f + .02f, f + .16f, y - .5f, y - .36f, s * .5f, s * (z + .1f), .03f, .02f);
		pulley(wheels[1], at, .2f, 2.5f);
		if (pump) {
			wheels.push_back({ d() * .62f, -s * .1f, .4f });
			pulley(wheels[2], at, .2f, 1.5f);
			can(p, { at + .05f, wheels[2].y, wheels[2].z }, { f, wheels[2].y, wheels[2].z }, .2f);
		}
		belt(wheels, at, .17f);
	}
	void filter(const Paint &p, float px, float y, float s) {
		const float w = std::max(swing / B + .05f, .62f);
		can(CAST, { px, y, s * (w - .1f) }, { px, y, s * (w + .12f) }, .3f);
		can(p, { px, y, s * (w + .12f) }, { px, y, s * (w + .95f) }, .37f, .08f);
	}
	void oil_cap(const Paint &p, float px, float y, float z) {
		can(p, { px, y - .05f, z }, { px, y + .12f, z }, .2f, .03f, 20);
		box(p, px - .17f, px + .17f, y + .08f, y + .19f, z - .04f, z + .04f, .03f, .02f);
	}
	// Leads from a distributor to the plugs in the valley.
	void leads(const Paint &p, V3 cap, float y, float z = 0) {
		for (size_t i = 0; i < count(); i++) {
			const float px = at(i), bow = .25f + .07f * float(i % 3);
			can(PLASTIC, { px, y - .1f, z }, { px, y + .1f, z }, .08f, .02f, 14);
			pipe(p, { { { px, y + .08f, z }, .04f }, { { px + (cap.x > px ? .15f : -.15f), y + bow, z + (cap.z - z) * .1f }, .04f }, { { (px + cap.x) / 2, y + bow + .02f, z + (cap.z - z) * .35f + .05f * float(i) - .1f }, .04f }, { cap + V3{ 0, .05f * float(i) - .08f, .04f * float(i) - .06f }, .04f } }, 8);
		}
	}
	void distributor(V3 at_, V3 way, const Paint &cap = PLASTIC) {
		can(CAST, at_, at_ + way * .3f, .22f);
		can(cap, at_ + way * .3f, at_ + way * .62f, .27f, .06f);
		for (int i = 0; i < 4; i++) {
			const Place q = towards(at_, at_ + way);
			const V3 off = q.x * (cosf(PI / 2 * i) * .15f) + q.z * (sinf(PI / 2 * i) * .15f);
			can(cap, at_ + way * .6f + off, at_ + way * .75f + off, .05f, .01f, 10);
		}
	}

	// --- Intakes. s is the side that they are on.
	struct Plenum {
		float y = .55f, z = 1.75f, r = .4f; // From the top of the block.
		float runner = .23f, lift = .15f, port = .45f;
		float throttle = -1; // The end that the air comes in: -1 at the pulley, 1 at the flywheel.
		bool flat = false;   // A box instead of a round one.
	};
	void plenum(const Paint &p, float s, const Plenum &w) {
		const float y = d() + w.y, port = d() + w.port, face = .74f, f = at(0) - .4f, t = at(count() - 1) + .4f;
		for (size_t i = 0; i < count(); i++) {
			box(p, at(i) - .33f, at(i) + .33f, port - .3f, port + .3f, s * (face - .06f), s * (face + .07f), .1f, .02f);
			for (float k : { -.25f, .25f })
				bolt({ at(i) + k, port + .2f * (k > 0 ? 1 : -1), s * (face + .07f) }, { 0, 0, s }, .04f);
			pipe(p, { { { at(i), port, s * face }, w.runner }, { { at(i), port + w.lift * .6f, s * (face + (w.z - face) * .35f) }, w.runner }, { { at(i), (port + y) / 2 + w.lift, s * (face + (w.z - face) * .7f) }, w.runner * 1.03f }, { { at(i), y, s * w.z }, w.runner * 1.1f } }, 18);
			// An injector for each, and the rail that feeds them.
			can(PLASTIC, { at(i), port + .2f, s * (face + .18f) }, { at(i), port + .5f, s * (face + .3f) }, .07f, .02f, 12);
		}
		can(ALLOY, { f + .2f, port + .53f, s * (face + .31f) }, { t - .2f, port + .53f, s * (face + .31f) }, .075f, .02f, 14);
		if (w.flat)
			box(p, f, t, y - w.r * .8f, y + w.r * .8f, s * (w.z - w.r), s * (w.z + w.r), w.r * .35f, .1f);
		else
			can(p, { f, y, s * w.z }, { t, y, s * w.z }, w.r, .14f, 32);
		const float e = w.throttle < 0 ? f : t, o = w.throttle;
		can(CAST, { e - o * .05f, y, s * w.z }, { e + o * .12f, y, s * w.z }, .34f);
		can(ALLOY, { e + o * .12f, y, s * w.z }, { e + o * .42f, y, s * w.z }, .29f);
		can(DARK_CAST, { e + o * .27f, y + .2f, s * w.z }, { e + o * .27f, y + .42f, s * w.z }, .12f); // Its lever.
		clamp({ e + o * .52f, y, s * w.z }, { 1, 0, 0 }, .28f);
	}

	// --- Exhausts. s is the side that they are on.
	void cast_manifold(const Paint &p, float s, V3 to_, float port = .38f, float r = .2f) {
		const float y = d() + port;
		for (size_t i = 0; i < count(); i++) {
			box(p, at(i) - .28f, at(i) + .28f, y - .25f, y + .25f, s * .7f, s * .82f, .09f, .02f);
			for (float k : { -.2f, .2f })
				bolt({ at(i) + k, y + k, s * .82f }, { 0, 0, s }, .045f);
			const float side = to_.x - at(i);
			pipe(p, { { { at(i), y, s * .75f }, r }, { { at(i) + side * .08f, y - .02f, s * 1.0f }, r }, { { at(i) + side * .55f, (y * 2 + to_.y) / 3, s * 1.15f }, r * 1.08f }, { to_, r * 1.3f } }, 16);
		}
	}
	// A snail around a line along X, that grows until it leaves towards out (an angle from up to +Z).
	void snail(const Paint &p, V3 at_, float r, float wide, float out, float way, float leave) {
		std::vector<Knot> round;
		for (int i = 0; i <= 16; i++) {
			const float share = i / 16.0f, a = out - way * (1 - share) * 1.85f * PI - way * PI / 2, q = wide * (.42f + .58f * share);
			round.push_back({ at_ + V3{ 0, cosf(a) * (r * .62f + q), sinf(a) * (r * .62f + q) }, q });
		}
		const V3 gone{ 0, cosf(out), sinf(out) };
		round.push_back({ round.back().at + gone * leave, wide });
		pipe(p, round, 18);
		can(p, at_ - V3{ wide * .8f, 0, 0 }, at_ + V3{ wide * .8f, 0, 0 }, r * .95f, .04f, 30);
	}
	struct Turbo {
		V3 at;
		float r = .42f, s = -1; // s is the side of the engine that it is on.
		float cold = -1;        // The end of its cold half: -1 towards the pulley.
		float out = PI;         // Where the squeezed air leaves, as an angle from up to +Z.
		bool shield = false, down = true, inlet = true;
	};
	// Gives back where the squeezed air comes out.
	V3 turbo(const Turbo &t, const Paint &hot = HOT_IRON) {
		const V3 x_{ t.cold, 0, 0 };
		const V3 cold = t.at + x_ * .38f, warm = t.at - x_ * .34f;
		can(DARK_CAST, t.at + x_ * .3f, t.at - x_ * .25f, .22f);
		can(DARK_CAST, t.at + x_ * .14f, t.at - x_ * .1f, .3f);
		snail(hot, warm, t.r * .82f, .2f, 0, t.s, .1f);
		can(hot, warm - x_ * .1f, warm - x_ * .42f, .31f);
		can(hot, warm - x_ * .4f, warm - x_ * .48f, .4f);
		snail(CAST, cold, t.r, .17f, t.out, t.s, .3f);
		turned(CAST, cold, cold + x_, { { 0, 0 }, { t.r * .95f, .1f }, { t.r * .7f, .2f }, { .29f, .26f }, { .29f, .5f }, { .24f, .5f }, { .22f, .3f }, { 0, .3f } }, 32);
		for (int i = 0; i < 6; i++) {
			const float a = PI / 3 * i;
			bolt(cold + V3{ t.cold * .15f, cosf(a) * t.r * .86f, sinf(a) * t.r * .86f }, x_, .035f);
		}
		// The can that opens its bypass, and its rod.
		const V3 can_ = cold + V3{ t.cold * .02f, t.r + .35f, t.s * .28f };
		can(BRASS, can_, can_ - x_ * .28f, .17f, .04f, 24);
		can(STEEL, can_ - x_ * .28f, warm + V3{ -t.cold * .3f, t.r * .7f, t.s * .3f }, .025f, .005f, 8);
		pipe(STEEL, { { t.at + V3{ 0, .25f, 0 }, .045f }, { t.at + V3{ 0, .6f, -t.s * .1f }, .045f }, { t.at + V3{ .1f, .7f, -t.s * .5f }, .045f } }, 8); // Oil
		pipe(RUBBER, { { t.at - V3{ 0, .25f, 0 }, .07f }, { t.at - V3{ 0, .7f, t.s * .05f }, .07f }, { t.at - V3{ 0, 1.1f, t.s * .4f }, .07f } }, 10);
		if (t.inlet)
			clamp(cold + x_ * .62f, x_, .29f), pipe(PLASTIC, { { cold + x_ * .7f, .3f }, { cold + x_ * 1.0f, .3f }, { cold + x_ * 1.25f + V3{ 0, .25f, t.s * .1f }, .31f }, { cold + x_ * 1.35f + V3{ 0, .7f, t.s * .15f }, .32f } }, 20);
		if (t.down) {
			const V3 end = warm - x_ * .48f;
			pipe(HOT_STEEL, { { end, .3f }, { end - x_ * .25f, .3f }, { end - x_ * .48f - V3{ 0, .3f, 0 }, .3f }, { end - x_ * .5f - V3{ 0, 1.0f, 0 }, .3f }, { { end.x - t.cold * .55f, -.9f, end.z + t.s * .02f }, .3f } }, 20);
		}
		if (t.shield) { // A bent sheet over the hot half.
			const float x0 = std::min(warm.x - .38f, warm.x + .3f), x1 = std::max(warm.x - .3f, warm.x + .38f), y = t.at.y + t.r + .32f, z = t.at.z;
			box(SHIELD, x0, x1, y, y + .03f, z - .42f, z + .42f, .012f, .008f);
			in(Place{ { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, V3{ 0, y, z + t.s * .42f } * B } * leaning(t.s * 2.6f), [&] { box(SHIELD, x0, x1, 0, .5f, -.015f, .015f, .012f, .008f); });
			for (float k : { x0 + .1f, x1 - .1f })
				bolt({ k, y + .03f, z }, { 0, 1, 0 }, .05f);
		}
		return cold + V3{ 0, cosf(t.out), sinf(t.out) } * (.35f) + V3{ 0, cosf(t.out - t.s * PI / 2), sinf(t.out - t.s * PI / 2) } * (t.r * .62f + .17f);
	}
	// Bent pipes from each cylinder into one another, for engines without a turbo.
	void headers(const Paint &p, float s, float r, const std::vector<V3> &joins, V3 end, float port = .38f) {
		const float y = d() + port;
		for (size_t i = 0; i < count(); i++) {
			box(STEEL, at(i) - .3f, at(i) + .3f, y - .24f, y + .24f, s * .72f, s * .79f, .09f, .01f);
			for (float k : { -.21f, .21f })
				bolt({ at(i) + k, y + k * .8f, s * .79f }, { 0, 0, s }, .045f);
			const V3 to_ = joins[joins.size() == 1 ? 0 : i == 0 || i + 1 == count() ? 0 : 1];
			const float off = .13f * (i % 2 ? 1.0f : -1.0f);
			pipe(p, { { { at(i), y, s * .76f }, r }, { { at(i), y - .02f, s * 1.1f }, r }, { { at(i) + (to_.x - at(i)) * .25f, y - .35f, s * 1.36f }, r }, { { to_.x + (at(i) - to_.x) * .25f + off, to_.y + (y - to_.y) * .3f, to_.z + s * .04f }, r }, { to_ + V3{ off, 0, 0 }, r } }, 16);
		}
		for (const V3 &j : joins) {
			pipe(p, { { j + V3{ 0, .3f, 0 }, r * 1.35f }, { j + V3{ 0, .08f, 0 }, r * 1.75f }, { j - V3{ 0, .14f, 0 }, r * 1.6f }, { j - V3{ 0, .4f, 0 }, r * 1.25f }, { j * .4f + end * .6f, r * 1.25f }, { end, r * 1.4f } }, 18);
		}
	}
};

using Making = void (*)(Maker &);

// --- More pieces, for some of the engines
bool has_turbo(const Maker &m) { return m.spec.turbo.boost_bar > 0 && m.spec.turbo.kind == Charger::Turbo; }
bool has_blower(const Maker &m) { return m.spec.turbo.boost_bar > 0 && m.spec.turbo.kind != Charger::Turbo; }
// One side of a V or a flat engine, upright, with only its own cylinders. s is the side of its intake.
template <class Work>
void banks(Maker &m, Work work) {
	const auto all = m.x;
	const float first = m.first, last = m.last;
	for (size_t b = 0; b < m.body.layout.banks.size(); b++) {
		m.x.clear();
		for (size_t i = 0; i < all.size(); i++)
			if (m.body.layout.bank[i] == int(b))
				m.x.push_back(all[i]);
		m.first = m.x.front() - m.pitch / 2, m.last = m.x.back() + m.pitch / 2;
		m.in(leaning(m.body.layout.banks[b] * RAD), [&] { work(m.body.layout.intake_side(b), int(b)); });
	}
	m.x = all, m.first = first, m.last = last;
}
// Half of the cylinders of a V.
void bank_block(Maker &m, const Paint &p) {
	const float y = m.d(), low = .3f;
	m.box(p, m.from(), m.to(), low, y, -.57f, .57f, .04f);
	for (size_t i = 0; i < m.count(); i++) {
		m.can(p, { m.at(i), low, 0 }, { m.at(i), y - .1f, 0 }, .64f, .05f, 36);
		for (float s : { -1.0f, 1.0f })
			m.can(BOLT, { m.at(i), y - .5f, s * .6f }, { m.at(i), y - .5f, s * .66f }, .15f, .02f);
	}
	m.box(p, m.from(), m.to(), y - .1f, y - .03f, -.72f, .72f, .02f, .01f);
}
void crankcase(Maker &m, const Paint &p, float top = .95f) {
	const float w = std::max(m.swing / m.B + .05f, .62f);
	m.slab(p, { { -.3f, -w }, { w * .5f, -w }, { w * top, -w * .5f }, { w * top, w * .5f }, { w * .5f, w }, { -.3f, w } }, m.from(), m.to(), .04f, { .1f, 0 });
}
void fan(Maker &m, float y, float z, float r, int blades, float turns, const Paint &p) {
	const float at = m.body.pulley_x / m.B - .28f;
	m.turning(turns, y, z, [&] {
		m.can(CAST, { at - .08f, y, z }, { at + .3f, y, z }, r * .22f, .03f);
		for (int i = 0; i < blades; i++)
			m.in(Place{ { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, { 0, y * m.B, z * m.B } } * leaning(2 * PI * i / blades) * Place{ { cosf(.5f), 0, sinf(.5f) }, { 0, 1, 0 }, { -sinf(.5f), 0, cosf(.5f) }, { at * m.B, 0, 0 } }, [&] {
				m.box(p, -.02f, .02f, r * .16f, r, -r * .17f, r * .17f, .1f, .005f);
			});
	});
}
// Open trumpets, one above each place.
void trumpet(Maker &m, V3 from, V3 to, float r, const Paint &p = ALLOY) {
	const float tall = sqrtf(dot(to - from, to - from));
	m.turned(p, from, to, { { r, 0 }, { r, tall * .55f }, { r * 1.12f, tall * .8f }, { r * 1.4f, tall * .96f }, { r * 1.55f, tall }, { r * 1.38f, tall }, { r * 1.02f, tall * .8f }, { r * .88f, tall * .5f }, { r * .88f, 0 } }, 32);
	m.can(PLASTIC, from + (to - from) * .05f, from + (to - from) * .1f, r * .9f, .01f);
}
// A ribbed box that cools the air, flat before it is turned.
void cooler(Maker &m, V3 low, V3 high, const Paint &tanks = CAST) {
	const float ends = (high.z - low.z) * .14f;
	m.box(DARK_CAST, low.x + .02f, high.x - .02f, low.y + .04f, high.y - .04f, low.z + ends, high.z - ends, .02f, .01f);
	for (int i = 0; i <= 14; i++) {
		const float q = low.x + .04f + (high.x - low.x - .1f) * i / 14;
		m.box(ALLOY, q, q + .025f, low.y, high.y, low.z + ends, high.z - ends, .01f, .005f);
	}
	m.box(tanks, low.x, high.x, low.y - .03f, high.y + .03f, low.z, low.z + ends + .03f, .12f, .06f);
	m.box(tanks, low.x, high.x, low.y - .03f, high.y + .03f, high.z - ends - .03f, high.z, .12f, .06f);
}

// --- The engines, each as it is in its car
constexpr V3 X{ 1, 0, 0 }, BACK{ 0, 0, -1 };

void integrale(Maker &m) {
	m.block(IRON, IRON);
	m.head(CAST);
	m.timing(PLASTIC);
	m.twin_cover(CRACKLE, CRACKLE);
	const float top = m.cam_y() + .33f;
	m.box(RED, m.from() + .5f, m.to() - .5f, m.d() + 1.2f, top + .02f, -.24f, .24f, .05f, .03f);
	m.text(ALLOY, "LANCIA", { 0, top + .02f, 0 }, X, BACK, .3f);
	m.oil_cap(PLASTIC, m.to() - .5f, top, .55f);
	m.belts(1);
	m.plenum(CAST, 1, { .75f, 1.6f, .36f, .22f, .2f, .45f, 1 });
	const Maker::Turbo t{ { -.1f, m.d() - .35f, -1.6f }, .44f, -1, -1, PI, true };
	m.cast_manifold(HOT_IRON, -1, t.at + V3{ .34f, .5f, .1f });
	m.turbo(t);
	m.filter(PLASTIC, m.from() + 1.2f, .1f, -1);
	m.distributor({ m.to(), m.cam_y(), .55f }, X);
	m.leads(RUBBER, { m.to() + .7f, m.cam_y(), .55f }, top - .02f);
}

void red_block(Maker &m) {
	constexpr Paint red{ .50f, .035f, .02f, .5f, 0, .5f };
	m.block(red, red);
	m.head(CAST);
	m.timing(PLASTIC, -.35f, .5f);
	m.slim_cover(CAST, .42f);
	const float top = m.cam_y() + .36f;
	for (int i = 0; i < 5; i++) // The ribs on the cover.
		m.box(CAST, m.from() + .4f, m.to() - .4f, top - .02f, top + .03f, -.2f + .1f * i - .02f, -.2f + .1f * i + .02f, .01f, .005f);
	m.oil_cap(PLASTIC, m.from() + .8f, top, 0);
	m.belts(1, .7f, 1.2f);
	m.plenum(CAST, 1, { .7f, 1.75f, .3f, .2f, .3f, .45f, -1 });
	const Maker::Turbo t{ { .2f, m.d() + .1f, -1.6f }, .46f, -1, -1, PI };
	m.cast_manifold(HOT_IRON, -1, t.at + V3{ .34f, .3f, .1f }, .5f);
	m.turbo(t);
	constexpr Paint blue{ .02f, .05f, .22f, .4f, 0, 0 };
	m.filter(blue, m.from() + 1.5f, .2f, -1);
	// Its distributor stands on the block, and the fuel distributor feeds four thin pipes.
	m.distributor({ m.to() - .9f, m.d() - .5f, .6f }, unit({ .3f, .7f, .6f }), RED);
	m.box(RED, m.from() - .27f, m.from() - .22f, m.d() + .75f, m.d() + .95f, -.2f, .2f, .02f, .005f); // The badge on the belt's cover
	m.can(CAST, { m.to() + .2f, m.d() + .5f, 1.9f }, { m.to() + .2f, m.d() + .85f, 1.9f }, .4f, .05f);
	m.can(IRON, { m.to() + .2f, m.d() + .85f, 1.9f }, { m.to() + .2f, m.d() + 1.2f, 1.9f }, .24f, .04f);
	for (size_t i = 0; i < m.count(); i++)
		m.pipe(STEEL, { { { m.to() + .2f, m.d() + 1.2f, 1.9f }, .03f }, { { m.to() - .2f, m.d() + 1.5f + .05f * i, 1.7f }, .03f }, { { m.at(i) + .3f, m.d() + 1.25f, 1.25f }, .03f }, { { m.at(i), m.d() + .8f, .95f }, .03f } }, 8);
	fan(m, m.d() * .62f, -.1f, 1.45f, 5, 1.5f, PLASTIC);
}

void primera(Maker &m) {
	m.block(CAST, CAST);
	m.head(CAST);
	m.timing(CAST, -.4f, .44f, .2f);
	m.broad_cover(CRACKLE, 1.5f);
	const float top = m.d() + 1.5f;
	m.box(PLASTIC, m.from() + .35f, m.to() - .35f, top - .03f, top + .05f, -.2f, .2f, .04f, .02f);
	m.text(ALLOY, "NISSAN", { -.6f, top, .45f }, X, BACK, .24f);
	m.text(ALLOY, "16 VALVE", { .8f, top, -.45f }, X, BACK, .2f);
	m.oil_cap(PLASTIC, m.from() + .5f, top, -.5f);
	m.belts(1);
	m.plenum(CAST, 1, { 1.15f, 1.7f, .42f, .24f, .1f, .4f, 1 });
	m.headers(HOT_IRON, -1, .19f, { { -.4f, m.d() - 1.3f, -1.35f }, { .4f, m.d() - 1.3f, -1.35f } }, { .6f, -.8f, -1.1f });
	m.filter(PLASTIC, m.from() + 1.3f, .1f, 1);
	m.distributor({ m.to(), m.cam_y(), .5f }, X);
	m.leads(RUBBER, { m.to() + .7f, m.cam_y(), .5f }, top);
}

void laurel(Maker &m) {
	constexpr Paint champagne{ .60f, .52f, .38f, .45f, .55f, .3f };
	m.block(IRON, IRON, .55f);
	m.head(CAST);
	m.timing(PLASTIC);
	m.twin_cover(champagne, PLASTIC);
	const float top = m.cam_y() + .33f, y = m.d();
	// The coils are under a black lid with a silver plate on it.
	m.box(CRACKLE, m.from() + .15f, m.to() - .15f, y + 1.2f, top + .01f, -.27f, .27f, .06f, .04f);
	m.box(ALLOY, -2.25f, 1.1f, top, top + .035f, -.19f, .19f, .015f, .01f);
	m.text(PLASTIC, "NISSAN", { -1.45f, top + .035f, 0 }, X, BACK, .26f, .18f);
	m.text(PLASTIC, "TWIN CAM 24", { .22f, top + .035f, 0 }, X, BACK, .15f, .16f);
	m.oil_cap(PLASTIC, m.from() + .5f, top, .55f);
	m.belts(1);
	// The box of the intake has a bulge for each pipe, and the air comes in from across the engine.
	const float py = y + 1.05f, pz = 1.75f;
	for (size_t i = 0; i < m.count(); i++) {
		const float x = m.at(i);
		m.box(CAST, x - .33f, x + .33f, y + .15f, y + .75f, .68f, .81f, .1f, .02f);
		m.pipe(CAST, { { { x, y + .45f, .74f }, .22f }, { { x, y + .45f, 1.2f }, .22f }, { { x, y + .6f, 1.75f }, .24f }, { { x, py, 1.95f }, .3f } }, 18);
		m.can(CAST, { x, py - .1f, pz + .3f }, { x, py + .42f, pz - .3f }, .5f, .16f, 28);
		m.can(PLASTIC, { x, y + .7f, .95f }, { x, y + 1.0f, 1.05f }, .07f, .02f, 12);
	}
	m.box(CAST, m.at(0) - .45f, m.at(m.count() - 1) + .45f, py - .2f, py + .42f, pz - .42f, pz + .4f, .2f, .12f);
	const float tx = m.at(4), ty = py + .45f;
	m.can(CAST, { tx, ty, pz - .1f }, { tx, ty + .05f, pz - .6f }, .36f);
	m.can(ALLOY, { tx, ty + .05f, pz - .6f }, { tx, ty + .1f, pz - .9f }, .3f);
	m.clamp({ tx, top + .42f, .62f }, { 0, -.05f, 1 }, .27f);
	m.pipe(ALLOY, { { { tx, top + .42f, .55f }, .27f }, { { tx - .05f, top + .45f, 0 }, .27f }, { { tx - .3f, top + .42f, -.7f }, .27f }, { { tx - 1.1f, top + .2f, -1.35f }, .27f }, { { tx - 2.2f, top - .3f, -1.75f }, .27f } }, 20);
	const Maker::Turbo t{ { .3f, y - .1f, -1.65f }, .42f, -1, -1, PI, true };
	m.cast_manifold(HOT_IRON, -1, t.at + V3{ .34f, .5f, .1f });
	m.turbo(t);
	m.filter(PLASTIC, .3f, .3f, 1);
	fan(m, y * .62f, -.1f, 1.6f, 7, 1.5f, PLASTIC);
	// At the front the sensor on the end of a camshaft.
	m.can(CAST, { m.from() - .24f, m.cam_y(), -.55f }, { m.from() - .5f, m.cam_y(), -.55f }, .3f, .04f);
	m.can(ALLOY, { m.from() - .5f, m.cam_y(), -.55f }, { m.from() - .56f, m.cam_y(), -.55f }, .2f, .02f);
}

void impreza(Maker &m) {
	m.body.cut = { 0, 1, 0 }, m.body.cut_top = true;
	crankcase(m, CAST);
	m.oil_pan(IRON, .62f, .35f);
	const float f = m.from(), t = m.to(), d = m.d();
	banks(m, [&](float, int) {
		bank_block(m, CAST);
		m.head(CAST, .85f);
		m.timing(PLASTIC, -.2f, .42f, .3f);
		m.in({}, [&] { m.twin_cover(DARK_CAST, DARK_CAST, .3f, .22f); });
	});
	m.box(PLASTIC, f - .34f, f - .02f, -.6f, .62f, -.9f, .9f, .2f, .04f);
	// The runners come up from both sides to a low box in the middle.
	for (size_t i = 0; i < m.count(); i++) {
		const float s = m.body.layout.bank[i] ? 1 : -1, x = m.at(i);
		m.box(CAST, x - .33f, x + .33f, .68f, .8f, s * (d + .15f), s * (d + .75f), .05f);
		m.pipe(CAST, { { { x, .74f, s * (d + .45f) }, .23f }, { { x, 1.15f, s * (d + .35f) }, .23f }, { { x * .9f, 1.6f, s * (d - .35f) }, .24f }, { { x * .75f, 1.78f, s * .9f }, .25f }, { { x * .7f, 1.75f, s * .3f }, .27f } }, 18);
		m.can(PLASTIC, { x, 1.1f, s * (d + .55f) }, { x, 1.45f, s * (d + .7f) }, .07f, .02f, 12);
	}
	m.box(CAST, -.95f, 1.0f, 1.45f, 2.05f, -.5f, .5f, .2f, .12f);
	m.text(CAST, "SUBARU", { .02f, 2.05f, 0 }, X, BACK, .24f);
	m.can(CAST, { -.9f, 1.75f, 0 }, { -1.25f, 1.75f, 0 }, .33f);
	m.can(ALLOY, { -1.25f, 1.75f, 0 }, { -1.5f, 1.75f, 0 }, .29f);
	// The cooler lies over the back, under the scoop in the bonnet.
	m.in(Place{ { cosf(.12f), -sinf(.12f), 0 }, { sinf(.12f), cosf(.12f), 0 }, { 0, 0, 1 }, V3{ t + .9f, 2.35f, 0 } * m.B }, [&] { cooler(m, { -.75f, 0, -1.7f }, { .75f, .5f, 1.7f }); });
	m.pipe(RUBBER, { { { t + .1f, 2.45f, .6f }, .28f }, { { t - .25f, 2.4f, .45f }, .28f }, { { t - .5f, 2.0f, .2f }, .28f }, { { t - .55f, 1.8f, 0 }, .28f } }, 18);
	// The turbo is behind the right side, and the pipes run to it underneath.
	const Maker::Turbo u{ { t + .75f, 1.0f, -2.1f }, .42f, -1, -1, 0, true, true, true };
	for (size_t i = 0; i < m.count(); i++) {
		const float s = m.body.layout.bank[i] ? 1 : -1, x = m.at(i);
		m.box(HOT_IRON, x - .28f, x + .28f, -.83f, -.7f, s * (d + .12f), s * (d + .62f), .05f);
		m.pipe(HOT_STEEL, { { { x, -.75f, s * (d + .38f) }, .2f }, { { x, -1.05f, s * (d + .3f) }, .2f }, { { x + .3f, -1.3f, s * (d - .1f) }, .2f }, { { t - .5f, -1.35f, s * (d - .4f) }, .22f } }, 16);
	}
	m.pipe(HOT_STEEL, { { { t - .5f, -1.35f, d - .4f }, .23f }, { { t - .15f, -1.42f, 1.0f }, .23f }, { { t - .1f, -1.45f, -.6f }, .23f }, { { t - .5f, -1.35f, -(d - .4f) }, .23f } }, 16);
	m.pipe(HOT_STEEL, { { { t - .5f, -1.35f, -(d - .4f) }, .25f }, { { t + .3f, -1.2f, -(d - .3f) }, .25f }, { { t + .95f, -.4f, -2.1f }, .25f }, { u.at + V3{ .34f, -.2f, .1f }, .25f } }, 16);
	const V3 air = m.turbo(u);
	m.pipe(CAST, { { air, .2f }, { air + V3{ .05f, .45f, .05f }, .22f }, { { t + .55f, 2.35f, -1.15f }, .26f } }, 18);
	// Alternator and steering pump on top, with one belt.
	const float at = m.body.pulley_x / m.B;
	const std::vector<Maker::Wheel> wheels{ { 0, 0, .57f }, { 1.3f, .95f, .2f }, { 1.3f, -.9f, .3f } };
	m.belt(wheels, at, .17f);
	m.pulley(wheels[1], at, .2f, 2.5f);
	m.pulley(wheels[2], at, .2f, 2);
	m.can(CAST, { at + .14f, 1.3f, .95f }, { at + .9f, 1.3f, .95f }, .4f, .07f);
	m.can(IRON, { at + .14f, 1.3f, -.9f }, { at + .7f, 1.3f, -.9f }, .3f, .05f);
	m.can(PLASTIC, { f + .5f, -1.0f, .5f }, { f + .5f, -1.75f, .5f }, .36f, .08f);
}

void evo(Maker &m) {
	constexpr Paint red{ .58f, .012f, .012f, .35f, 0, .15f };
	m.block(IRON, IRON);
	m.head(CAST);
	m.timing(PLASTIC);
	const float y = m.d(), top = y + 1.52f, h = .86f, f = m.from() + .03f, t = m.to() - .03f;
	// One cover with a steep side, and a ribbed lid over the plugs.
	m.slab(red, { { y + .94f, -h }, { top - .3f, -h + .04f }, { top - .02f, -.42f }, { top, -.36f }, { top, .36f }, { top - .02f, .42f }, { top - .3f, h - .04f }, { y + .94f, h } }, f, t, .06f, { y + 1, 0 });
	m.box(red, f - .03f, t + .03f, y + .93f, y + 1.0f, -h - .05f, h + .05f, .02f, .01f);
	for (int i = 0; i < 6; i++)
		for (float s : { -1.0f, 1.0f })
			m.bolt({ f + .1f + (t - f - .2f) * i / 5, y + 1.0f, s * (h + .02f) }, { 0, 1, 0 }, .04f);
	m.box(CRACKLE, f + .2f, t - .1f, top - .04f, top + .06f, -.34f, .34f, .05f, .03f);
	for (int i = 0; i < 30; i++) {
		const float x = f + .3f + (t - f - .5f) * i / 29;
		m.box(CRACKLE, x - .025f, x + .025f, top + .04f, top + .085f, -.3f, x > -1.45f && x < 1.45f ? -.17f : .3f, .015f, .01f);
	}
	m.text(ALLOY, "MITSUBISHI", { 0, top + .06f, .06f }, X * -1, { 0, 0, 1 }, .27f, .18f);
	const V3 up = unit(V3{ 0, .28f, .4f });
	m.text(WHITE, "DOHC 16 VALVE", { -.1f, top - .165f, -.63f }, X * -1, up, .2f, .16f);
	m.oil_cap(PLASTIC, m.from() + .45f, top - .05f, .6f);
	m.belts(1);
	m.plenum(CAST, 1, { .85f, 1.8f, .42f, .24f, .15f, .42f, 1 });
	// The turbo hangs under the manifold, and a black sheet covers the hot side.
	const Maker::Turbo u{ { .05f, y - .55f, -1.55f }, .5f, -1, 1, PI, false };
	m.cast_manifold(HOT_IRON, -1, u.at + V3{ -.34f, .55f, .1f }, .38f, .21f);
	m.turbo(u);
	m.slab(PLASTIC, { { y + .62f, -.9f }, { y + .6f, -1.35f }, { y + .4f, -1.62f }, { y - .02f, -1.72f }, { y - .04f, -1.68f }, { y + .36f, -1.56f }, { y + .54f, -1.32f }, { y + .56f, -.9f } }, m.at(0) - .15f, m.at(3) + .1f, .01f, { y + .48f, -1.45f });
	for (float x : { -1.2f, 0.0f, 1.2f })
		m.can(BOLT, { x, y + .5f, -1.5f }, { x, y + .56f, -1.56f }, .1f, .02f, 12);
	m.filter(PLASTIC, 1.3f, .1f, -1);
}

void toyota(Maker &m, const Paint &cover) {
	m.block(IRON, IRON);
	m.head(CAST);
	m.timing(PLASTIC);
	m.twin_cover(cover, cover, .33f);
	m.oil_cap(PLASTIC, m.from() + .5f, m.cam_y() + .33f, .55f);
	m.belts(1);
	m.filter(PLASTIC, m.from() + 1.4f, .2f, 1);
	m.distributor({ m.to(), m.cam_y(), .55f }, X);
	m.leads(RUBBER, { m.to() + .7f, m.cam_y(), .55f }, m.d() + 1.3f);
}
void celica(Maker &m) {
	toyota(m, { .5f, .025f, .02f, .5f, 0, .3f });
	m.plenum(CAST, 1, { .8f, 1.75f, .4f, .24f, .15f, .42f, 1 });
	const Maker::Turbo t{ { 0, m.d() - .2f, -1.65f }, .46f, -1, -1, 0, true };
	m.cast_manifold(HOT_IRON, -1, t.at + V3{ .34f, .45f, .1f });
	const V3 air = m.turbo(t);
	// Its cooler sits on top of the engine, with water in it.
	const float y = m.cam_y() + .55f;
	m.box(CAST, -1.35f, 1.35f, y, y + .5f, -.75f, .75f, .14f, .08f);
	for (int i = 0; i < 9; i++)
		m.box(CAST, -1.1f + .27f * i, -1.04f + .27f * i, y + .48f, y + .54f, -.6f, .6f, .02f, .01f);
	m.pipe(RUBBER, { { { -1.0f, y + .25f, -.7f }, .28f }, { { -1.2f, y + .1f, -1.2f }, .28f }, { { air.x - .3f, y - .5f, -1.6f }, .27f }, { air + V3{ 0, .45f, 0 }, .24f }, { air, .2f } }, 18);
	m.pipe(RUBBER, { { { 1.3f, y + .25f, .3f }, .28f }, { { 1.8f, y + .2f, .6f }, .28f }, { { 2.4f, y - .3f, 1.3f }, .28f }, { { 2.4f, m.d() + .8f, 1.75f }, .28f } }, 18);
	for (float z : { -.35f, .35f })
		m.pipe(RUBBER, { { { -1.3f, y + .2f, z }, .1f }, { { -1.7f, y + .15f, z }, .1f }, { { -2.1f, y - .4f, z * 1.5f }, .1f } }, 12);
}
void mr2(Maker &m) {
	toyota(m, CAST);
	const float top = m.cam_y() + .33f;
	m.text(RED, "TWIN CAM 16", { .3f, top - .01f, .55f }, X, BACK, .2f);
	m.plenum(CAST, 1, { .95f, 1.75f, .42f, .24f, .15f, .42f, -1 });
	const Maker::Turbo t{ { 0, m.d() - .1f, -1.65f }, .46f, -1, -1, PI, true };
	m.cast_manifold(HOT_IRON, -1, t.at + V3{ .34f, .45f, .1f });
	m.turbo(t);
}

void transaxle(Maker &m) {
	m.body.turn = 3.7f;
	m.block(CAST, CAST);
	m.head(CAST);
	m.timing(PLASTIC, -.35f, .5f);
	m.slim_cover(DARK_CAST, .52f);
	const float top = m.cam_y() + .36f, y = m.d();
	m.text(ALLOY, "PORSCHE", { .1f, top, 0 }, X * -1, { 0, 0, 1 }, .5f, .17f);
	for (int i = 0; i < 6; i++)
		for (float s : { -1.0f, 1.0f })
			m.can(ALLOY, { m.from() + .35f + (m.to() - m.from() - .7f) * i / 5, top - .12f, s * .42f }, { m.from() + .35f + (m.to() - m.from() - .7f) * i / 5, top + .02f, s * .42f }, .07f, .02f, 12);
	m.belts(-1, .6f, 1.2f);
	// Four fat pipes swing up beside the cover and down into a box on the left.
	for (size_t i = 0; i < m.count(); i++) {
		const float x = m.at(i);
		m.box(CAST, x - .33f, x + .33f, y + .15f, y + .75f, .66f, .82f, .1f, .02f);
		m.pipe(CAST, { { { x, y + .45f, .74f }, .25f }, { { x, y + .75f, 1.0f }, .26f }, { { x * .97f, y + 1.45f, 1.1f }, .27f }, { { x * .9f - .05f, y + 1.85f, 1.6f }, .28f }, { { x * .8f - .15f, y + 1.55f, 2.2f }, .29f }, { { x * .72f - .25f, y + .8f, 2.45f }, .3f } }, 20);
	}
	m.can(CAST, { -1.75f, y + .75f, 2.45f }, { 1.35f, y + .75f, 2.45f }, .42f, .14f, 32);
	m.can(ALLOY, { -1.75f, y + .75f, 2.45f }, { -2.1f, y + .75f, 2.45f }, .32f);
	m.clamp({ -2.2f, y + .75f, 2.45f }, X, .3f);
	for (int i = 0; i < 7; i++) // Folds of the rubber pipe before it.
		m.can(RUBBER, { -2.42f - .11f * i, y + .75f, 2.45f }, { -2.5f - .11f * i, y + .75f, 2.45f }, .38f, .03f, 24);
	m.can(RUBBER, { -2.3f, y + .75f, 2.45f }, { -3.2f, y + .75f, 2.45f }, .33f);
	m.leads(RUBBER, { m.from() - .9f, m.cam_y() - .1f, .1f }, y + 1.0f, .62f);
	m.headers(HOT_STEEL, -1, .19f, { { -.35f, y - 1.2f, -1.35f }, { .35f, y - 1.2f, -1.35f } }, { 1.4f, -.7f, -1.2f });
	m.filter(PLASTIC, m.from() + .9f, .5f, -1);
	m.distributor({ m.from() - .26f, m.cam_y(), 0 }, X * -1);
	// The balance shafts, one on each side.
	for (float s : { -1.0f, 1.0f })
		m.can(CAST, { m.from() - .15f, s > 0 ? .9f : .3f, s * .8f }, { m.to() - .3f, s > 0 ? .9f : .3f, s * .8f }, .2f, .04f);
}

void stratos(Maker &m) {
	crankcase(m, CAST);
	m.oil_pan(CAST, std::max(m.swing / m.B + .05f, .62f), .3f);
	banks(m, [&](float s, int) {
		bank_block(m, CAST);
		m.head(CAST);
		m.timing(CAST, -.35f, .34f, .2f);
		// Each camshaft has a cover of its own.
		const float base = m.d() + .94f, y = m.cam_y();
		for (float k : { -1.0f, 1.0f }) {
			const float z = k * m.cam_z();
			m.slab(CRACKLE, { { base, z - .3f }, { y + .1f, z - .3f }, { y + .27f, z - .2f }, { y + .33f, z }, { y + .27f, z + .2f }, { y + .1f, z + .3f }, { base, z + .3f } }, m.from() + .03f, m.to() - .03f, .06f, { base + .05f, z });
			for (int i = 0; i < 4; i++)
				m.bolt({ m.from() + .3f + (m.to() - m.from() - .6f) * i / 3, y + .32f, z }, { 0, 1, 0 }, .06f, ALLOY);
		}
		for (size_t i = 0; i < m.count(); i++) {
			m.pipe(CAST, { { { m.at(i), m.d() + .5f, s * .75f }, .24f }, { { m.at(i), m.d() + .8f, s * 1.1f }, .24f }, { { m.at(i), m.d() + 1.5f, s * 1.45f }, .23f } }, 16);
			m.can(PLASTIC, { m.at(i), base, 0 }, { m.at(i), base + .3f, 0 }, .08f, .02f);
			m.pipe(RUBBER, { { { m.at(i), base + .3f, 0 }, .04f }, { { m.at(i) + .2f, y + .5f, 0 }, .04f }, { { m.to() - .3f, y + .45f, s * .1f }, .04f }, { { m.to() + .3f, y - .2f, s * .4f }, .04f } }, 8);
		}
		m.headers(HOT_STEEL, -s, .19f, { { .3f, m.d() - 1.1f, -s * 1.25f } }, { 1.6f, -.5f, -s * 1.1f });
	});
	// Three carburettors with two barrels each stand between the heads.
	const float y = 3.05f;
	m.box(CAST, m.from() + .2f, m.to() - .2f, y - .15f, y + .02f, -.62f, .62f, .06f, .03f);
	for (int i = 0; i < 3; i++) {
		const float x = (i - 1) * m.pitch / m.B;
		m.box(ALLOY, x - .42f, x + .42f, y, y + .5f, -.52f, .52f, .06f, .04f);
		m.box(CAST, x - .4f, x + .4f, y + .1f, y + .4f, -.68f, .68f, .1f, .06f);
		m.can(BRASS, { x - .15f, y + .3f, .66f }, { x - .15f, y + .3f, .78f }, .08f, .02f);
		m.can(BRASS, { x + .15f, y + .22f, .66f }, { x + .15f, y + .22f, .74f }, .05f, .01f);
		for (float z : { -.26f, .26f })
			trumpet(m, { x, y + .48f, z }, { x, y + 1.05f, z }, .17f);
	}
	m.pipe(BRASS, { { { m.from(), y + .35f, .8f }, .04f }, { { 0, y + .38f, .82f }, .04f }, { { m.to() - .3f, y + .35f, .8f }, .04f } }, 8);
	const float at = m.body.pulley_x / m.B;
	const std::vector<Maker::Wheel> wheels{ { 0, 0, .57f }, { .9f, 1.35f, .22f } };
	m.belt(wheels, at, .17f);
	m.pulley(wheels[1], at, .2f, 2.5f);
	m.can(CAST, { at + .14f, .9f, 1.35f }, { at + .95f, .9f, 1.35f }, .38f, .06f);
}

void formula(Maker &m) {
	constexpr Paint carbon{ .02f, .021f, .024f, .25f, .1f, .12f }, metal{ .42f, .42f, .42f, .5f, .9f, .4f };
	m.body.pulley = .45f, m.body.wheel = .55f;
	const float w = std::max(m.swing / m.B + .05f, .62f);
	crankcase(m, metal, 1.05f);
	m.slab(metal, { { -.3f, -w }, { -.3f, w }, { -.62f, w * .85f }, { -.72f, w * .5f }, { -.72f, -w * .5f }, { -.62f, -w * .85f } }, m.from(), m.to(), .04f, { -.5f, 0 });
	for (float s : { -1.0f, 1.0f }) { // Pumps along both sides.
		m.can(metal, { m.from() + .2f, -.2f, s * (w + .2f) }, { m.to() - 1.0f, -.2f, s * (w + .2f) }, .24f, .04f);
		for (int i = 0; i < 5; i++)
			m.can(BOLT, { m.from() + .6f + i * .75f, -.2f, s * (w + .2f) }, { m.from() + .66f + i * .75f, -.2f, s * (w + .2f) }, .27f, .01f);
	}
	banks(m, [&](float s, int) {
		bank_block(m, metal);
		m.head(metal, .9f);
		m.timing(metal, -.3f, .4f, .16f);
		// A round cover over each camshaft with bands around it, and a plate of carbon between them.
		m.twin_cover(ALLOY, carbon, .3f, .25f);
		const float y = m.d();
		m.box(carbon, m.from() + .12f, m.to() - .12f, y + 1.1f, y + 1.36f, -.3f, .3f, .04f, .03f);
		m.text(WHITE, "COSWORTH", { 0, y + 1.36f, 0 }, X * -s, { 0, 0, s }, .34f, .17f);
		for (size_t i = 0; i <= m.count(); i++)
			for (float k : { -1.0f, 1.0f }) {
				const float x = m.from() + .15f + (m.to() - m.from() - .3f) * i / m.count(), z = k * m.cam_z(), c = m.cam_y() + .05f;
				m.can(metal, { x - .05f, c, z }, { x + .05f, c, z }, .315f, .01f, 32);
				m.bolt({ x, c + .3f, z }, { 0, 1, 0 }, .06f);
			}
		// Five into one, sweeping up at the back.
		const float o = -s;
		const V3 join{ m.to() + .35f, y - .15f, o * 1.55f };
		for (size_t i = 0; i < m.count(); i++) {
			const float x = m.at(i), a = 2 * PI * i / 5;
			m.can(HOT_STEEL, { x, y + .4f, o * .72f }, { x, y + .4f, o * .82f }, .3f, .02f);
			m.pipe(HOT_STEEL, { { { x, y + .4f, o * .78f }, .21f }, { { x + .1f, y + .32f, o * (1.15f + .06f * i) }, .21f }, { { x + .5f, y + .05f - .1f * i, o * (1.5f + .05f * (4 - i)) }, .21f }, { { join.x - .5f, join.y + cosf(a) * .28f, join.z + sinf(a) * .28f }, .2f }, { join + V3{ 0, cosf(a) * .17f, sinf(a) * .17f }, .19f } }, 16);
		}
		m.pipe(HOT_STEEL, { { join, .42f }, { join + V3{ .4f, .05f, 0 }, .32f }, { join + V3{ 1.1f, .5f, -o * .1f }, .32f }, { join + V3{ 1.7f, 1.3f, -o * .4f }, .34f } }, 22);
	});
	// Ten open trumpets, that an airbox covers in the car.
	const float low = 2.0f;
	for (size_t i = 0; i < m.count(); i++) {
		const float s = i < m.count() / 2 ? 1 : -1, x = m.at(i);
		m.pipe(metal, { { { x, low - .4f, s * .72f }, .25f }, { { x, low - .1f, s * .6f }, .25f }, { { x, low + .25f, s * .52f }, .24f } }, 18);
		trumpet(m, { x, low + .3f, s * .5f }, { x, low + 1.15f, s * .47f }, .235f, carbon);
		m.can(ALLOY, { x, low + .75f, s * .5f }, { x, low + .8f, s * .5f }, .29f, .01f);
	}
	m.box(carbon, m.from() + .1f, m.to() - .1f, low + .2f, low + .34f, -.88f, .88f, .1f, .03f);
	m.can(RED, { m.from() + .3f, low + .45f, 0 }, { m.to() - .3f, low + .45f, 0 }, .06f, .01f);
}

void willys(Maker &m) {
	constexpr Paint green{ .105f, .125f, .055f, .65f, 0, .5f }, rust{ .23f, .11f, .06f, .85f, .2f, .8f };
	const float y = m.d(), f = m.from(), t = m.to(), w = std::max(m.swing / m.B + .05f, .62f);
	m.slab(green, { { -.3f, -w }, { w * .7f, -w }, { w + .1f, -.6f }, { y, -.6f }, { y, 1.12f }, { y - 1.75f, 1.12f }, { y - 1.95f, w }, { -.3f, w } }, f, t, .03f, { y * .4f, .1f });
	for (size_t i = 0; i < m.count(); i++)
		m.can(green, { m.at(i), w * .9f, 0 }, { m.at(i), y - .1f, 0 }, .66f, .05f, 36);
	m.box(green, f, t, y - .1f, y - .01f, -.72f, 1.18f, .02f, .01f);
	m.oil_pan(green, w, .3f);
	// The door to the valve springs.
	m.box(green, f + .4f, t - .4f, y - 1.7f, y - .95f, 1.08f, 1.17f, .1f, .03f);
	// The head is a flat lid with many nuts.
	m.box(BRASS, f, t, y - .01f, y + .02f, -.72f, 1.18f, .01f, .005f);
	m.box(green, f, t, y + .02f, y + .3f, -.72f, 1.18f, .06f, .04f);
	m.box(green, f + .25f, t - .25f, y + .25f, y + .42f, -.45f, .75f, .14f, .1f);
	for (int i = 0; i < 5; i++)
		for (float z : { -.6f, .28f, 1.05f })
			m.bolt({ f + .12f + (t - f - .24f) * i / 4, y + (z == .28f ? .42f : .3f), z }, { 0, 1, 0 }, .08f);
	const V3 cap{ .6f, y - .1f, -1.15f };
	m.distributor({ .6f, y - 1.0f, -.95f }, { 0, 1, 0 });
	for (size_t i = 0; i < m.count(); i++) {
		const float x = m.at(i);
		m.can(WHITE, { x, y + .38f, .55f }, { x, y + .7f, .55f }, .07f, .02f, 12);
		m.can(STEEL, { x, y + .36f, .55f }, { x, y + .47f, .55f }, .1f, .02f, 6);
		m.pipe(RUBBER, { { { x, y + .7f, .55f }, .04f }, { { x + .1f, y + .95f, .3f }, .04f }, { { (x + cap.x) / 2, y + .75f, -.7f }, .04f }, { cap + V3{ .05f * i - .1f, -.05f, 0 }, .04f } }, 8);
	}
	m.pipe(green, { { { f + .4f, y + .35f, .1f }, .24f }, { { f + .3f, y + .65f, .1f }, .24f }, { { f, y + .85f, .1f }, .22f }, { { f - .4f, y + .87f, .1f }, .22f } }, 18); // Water to the radiator
	// Both manifolds are on the valves' side, one on the other, and the carburettor stands on top.
	const float port = y - .55f;
	for (size_t i = 0; i < m.count(); i++) {
		m.box(rust, m.at(i) - .22f, m.at(i) + .22f, port - .2f, port + .2f, 1.1f, 1.2f, .08f);
		m.pipe(rust, { { { m.at(i), port, 1.15f }, .2f }, { { m.at(i), port - .1f, 1.45f }, .2f }, { { m.at(i) * .8f, port - .3f, 1.65f }, .22f } }, 14);
	}
	m.can(rust, { f + .7f, port - .3f, 1.65f }, { t - .5f, port - .3f, 1.65f }, .25f, .08f);
	m.pipe(rust, { { { t - 1.0f, port - .3f, 1.65f }, .25f }, { { t - .8f, port - .9f, 1.7f }, .22f }, { { t - .75f, -.9f, 1.6f }, .2f } }, 16);
	for (float s : { -1.0f, 1.0f })
		m.pipe(green, { { { s * .95f, port + .15f, 1.15f }, .2f }, { { s * .85f, port + .2f, 1.5f }, .2f }, { { 0, port + .22f, 1.7f }, .21f } }, 16);
	m.can(green, { 0, port, 1.7f }, { 0, port + .5f, 1.7f }, .25f, .03f);
	m.can(CAST, { 0, port + .5f, 1.7f }, { 0, port + 1.0f, 1.7f }, .2f, .02f);
	m.box(CAST, -.45f, .3f, port + .75f, port + 1.15f, 1.45f, 1.95f, .08f, .05f);
	m.can(CAST, { 0, port + 1.1f, 1.7f }, { 0, port + 1.4f, 1.7f }, .25f, .03f);
	m.pipe(RUBBER, { { { 0, port + 1.35f, 1.7f }, .24f }, { { -.1f, port + 1.65f, 1.7f }, .24f }, { { -.6f, port + 1.75f, 1.75f }, .24f }, { { -1.4f, port + 1.7f, 1.85f }, .24f } }, 18);
	// The cover of the gears that turn the camshaft.
	m.slab(green, { { -.6f, 0 }, { -.35f, -.55f }, { .2f, -.6f }, { y - .85f, .3f }, { y - .75f, .8f }, { y - .95f, 1.1f }, { .2f, .75f }, { -.35f, .55f } }, f - .16f, f, .03f, { .8f, .3f });
	// Canister with the oil filter, generator and the fan.
	m.can(green, { -.5f, y - .3f, -1.35f }, { -.5f, y + .85f, -1.35f }, .4f, .05f);
	m.can(STEEL, { -.5f, y + .85f, -1.35f }, { -.5f, y + .95f, -1.35f }, .08f, .01f, 6);
	m.box(WHITE, -.7f, -.3f, y + .1f, y + .5f, -1.77f, -1.72f, .02f, .005f);
	m.pipe(BRASS, { { { -.5f, y - .3f, -1.35f }, .04f }, { { -.3f, y - .8f, -1.2f }, .04f }, { { -.1f, y - 1.6f, -.8f }, .04f } }, 8);
	const float at = m.body.pulley_x / m.B, fy = y * .72f;
	const std::vector<Maker::Wheel> wheels{ { 0, 0, .57f }, { fy, 0, .42f }, { fy - .5f, -1.35f, .3f } };
	m.belt(wheels, at, .14f);
	m.pulley(wheels[1], at, .18f, 1.5f, green);
	m.pulley(wheels[2], at, .18f, 2, PLASTIC);
	m.can(green, { at, fy, 0 }, { f, fy, 0 }, .28f);
	m.can(PLASTIC, { at + .15f, fy - .5f, -1.35f }, { at + 1.9f, fy - .5f, -1.35f }, .38f, .05f);
	fan(m, fy, 0, 1.75f, 4, 1.5f, PLASTIC);
	m.oil_cap(green, f + .5f, y - 1.0f, -.85f);
	m.can(green, { f + .5f, w * .5f, -w }, { f + .5f, y - 1.0f, -.85f }, .13f, .02f);
}

void wreck(Maker &m) {
	constexpr Paint rust{ .20f, .085f, .035f, .95f, .1f, 1 }, dirt{ .09f, .06f, .045f, .9f, .1f, 1 }, slime{ .10f, .28f, .02f, .12f, 0, 0 };
	m.block(dirt, rust);
	m.head(dirt);
	m.slim_cover(rust, .42f, m.from() + .03f, m.at(2) + .4f); // The end of it has broken off.
	m.belts(1, .75f, 1.15f, rust);
	m.timing(rust, -.35f, .4f, .1f);
	m.plenum(dirt, 1, { .7f, 1.6f, .3f, .2f, .15f, .45f, -1 });
	m.cast_manifold(rust, -1, { .4f, m.d() - .7f, -1.5f });
	m.pipe(rust, { { { .4f, m.d() - .6f, -1.5f }, .27f }, { { .45f, m.d() - 1.2f, -1.55f }, .27f }, { { .6f, m.d() - 1.7f, -1.7f }, .24f } }, 9); // Torn off
	m.filter(rust, m.from() + 1.4f, .1f, 1);
	// Slime comes out everywhere.
	auto blob = [&](V3 at, float r, float flat) {
		Line o;
		for (int i = 0; i <= 10; i++)
			o.push_back({ sinf(PI * i / 10) * r, -cosf(PI * i / 10) * r * flat });
		m.turned(slime, at, at + V3{ 0, 1, 0 }, o, 20);
	};
	const float top = m.cam_y() + .36f, y = m.d();
	for (int i = 0; i < 46; i++) { // The same every time, but without a pattern.
		const float a = fmodf(i * .6180f, 1), b = fmodf(i * .3247f + .2f, 1), c = fmodf(i * .7549f, 1), s = i % 2 ? 1.0f : -1.0f;
		const float x = m.from() + .2f + (m.to() - m.from() - .4f) * a, r = .07f + .16f * b * b;
		if (i % 3 == 0)
			blob({ x, x > m.at(2) + .4f ? y + .95f : top, s * .3f * c }, r * 1.3f, .4f);
		else {
			const float from = i % 3 == 1 ? y + .98f : y - .05f, long_ = .2f + .9f * c;
			m.pipe(slime, { { { x, from, s * .66f }, r * .6f }, { { x, from - long_ * .5f, s * .7f }, r * .4f }, { { x, from - long_, s * .69f }, r * .75f } }, 10);
			blob({ x, from - long_, s * .7f }, r * .8f, 1.2f);
		}
	}
	blob({ m.at(3), y + .98f, 0 }, .55f, .35f);
}

void truck(Maker &m) {
	constexpr Paint yellow{ .72f, .40f, .015f, .45f, 0, .3f };
	const float w = std::max(m.swing / m.B + .05f, .62f), d = m.d();
	crankcase(m, yellow, 1.1f);
	m.oil_pan(IRON, w, .1f);
	banks(m, [&](float s, int) {
		bank_block(m, yellow);
		m.timing(yellow, -.3f, .1f, .14f);
		// Every cylinder has a head and a cover of its own.
		for (size_t i = 0; i < m.count(); i++) {
			const float x = m.at(i);
			m.box(yellow, x - .54f, x + .54f, d, d + .95f, -.68f, .68f, .08f, .04f);
			m.box(CAST, x - .47f, x + .47f, d + .93f, d + 1.5f, -.47f, .47f, .16f, .1f);
			m.can(BOLT, { x, d + 1.48f, 0 }, { x, d + 1.6f, 0 }, .09f, .02f, 6);
			for (float k : { -.42f, .42f })
				for (float z : { -.58f, .58f })
					m.bolt({ x + k, d + .95f, z }, { 0, 1, 0 }, .07f);
			m.pipe(CAST, { { { x, d + .5f, s * .65f }, .24f }, { { x, d + .6f, s * .95f }, .25f }, { { x, d + .75f, s * 1.15f }, .28f } }, 16);
		}
		m.can(CAST, { m.from() + .2f, d + .8f, s * 1.2f }, { m.to(), d + .8f, s * 1.2f }, .33f, .1f);
		const float o = -s;
		const Maker::Turbo t{ { m.to() + .1f, d - .3f, o * 1.55f }, .55f, o, 1, s > 0 ? PI * .3f : -PI * .3f, false, false, false };
		m.cast_manifold(HOT_IRON, o, { m.to() - .35f, d + .15f, o * 1.35f }, .4f, .2f);
		m.turbo(t);
	});
	// The injection pump lies in the valley, with a steel pipe for each cylinder.
	const float y = 1.65f;
	m.box(IRON, -1.6f, 1.4f, y - .35f, y + .4f, -.4f, .4f, .1f, .05f);
	m.can(DARK_CAST, { 1.4f, y, 0 }, { 2.1f, y, 0 }, .42f, .08f);
	for (size_t i = 0; i < m.count(); i++) {
		const float lean = m.body.layout.banks[size_t(m.body.layout.bank[i])] * RAD, s = lean > 0 ? 1 : -1, x = m.at(i), from = -1.4f + .36f * i;
		const V3 end{ x, (d + 1.1f) * cosf(lean) + .5f * sinf(lean) * s, (d + 1.1f) * sinf(lean) - s * .5f * cosf(lean) };
		m.can(STEEL, { from, y + .38f, s * .15f }, { from, y + .55f, s * .15f }, .07f, .01f, 6);
		m.pipe(STEEL, { { { from, y + .5f, s * .15f }, .035f }, { { from, y + 1.0f, s * .25f }, .035f }, { { (from + x) / 2, y + 1.35f, s * .6f }, .035f }, { end, .035f } }, 8);
	}
	for (int i = 0; i < 2; i++) // Fuel and oil filters.
		m.can(i ? WHITE : yellow, { m.from() + .9f + i * .85f, .1f, w + .4f }, { m.from() + .9f + i * .85f, -1.1f, w + .4f }, .36f, .06f);
	m.box(yellow, m.from() + .5f, m.from() + 2.2f, .05f, .3f, w - .1f, w + .75f, .08f);
	const float at = m.body.pulley_x / m.B, fy = d * .62f;
	const std::vector<Maker::Wheel> wheels{ { 0, 0, .57f }, { fy, 0, .45f }, { .75f, 1.35f, .22f } };
	m.belt(wheels, at, .2f);
	m.pulley(wheels[1], at, .24f, 1);
	m.pulley(wheels[2], at, .24f, 2.5f);
	m.can(yellow, { at, fy, 0 }, { m.from(), fy, 0 }, .4f);
	m.can(CAST, { at + .14f, .75f, 1.35f }, { at + 1.0f, .75f, 1.35f }, .4f, .06f);
	fan(m, fy, 0, 1.9f, 8, 1, yellow);
}

// A supercharger around a line along X, and the belt that turns it. Its air leaves at the bottom, or a
// centrifugal one's to the side that s says.
void blower(Maker &m, float x0, float x1, float y, float z, float s = 1, float ahead = 0) {
	const float at = m.body.pulley_x / m.B - .3f - ahead;
	if (ahead > 0)
		m.can(STEEL, { at, 0, 0 }, { at + ahead + .4f, 0, 0 }, .3f);
	const Charger kind = m.spec.turbo.kind;
	const Maker::Wheel big{ 0, 0, .8f }, small{ y, z, kind == Charger::Centrifugal ? .36f : .52f };
	if (kind == Charger::Centrifugal) {
		const float x = at + .75f;
		m.snail(ALLOY, { x + .55f, y, z }, .62f, .24f, s * PI / 2, s, .5f);
		m.can(CAST, { at + .15f, y, z }, { x + .3f, y, z }, .42f, .06f, 32);
		m.can(CAST, { x + .1f, y, z }, { x + .32f, y, z }, .66f, .05f, 36);
		m.pipe(PLASTIC, { { { x + .75f, y, z }, .3f }, { { x + 1.1f, y, z }, .32f }, { { x + 1.5f, y + .25f, z }, .34f } }, 20);
	} else {
		// Two rotors side by side in a case with ribs across. A screw is slimmer and longer.
		const bool screw = kind == Charger::Screw;
		const float r = screw ? .42f : .5f, apart = r * .72f;
		Line o;
		for (int i = 0; i <= 14; i++) {
			const float a = -PI * .42f + PI * .84f * i / 14 + PI / 2;
			o.push_back({ y + cosf(a) * r, z + apart + sinf(a) * r });
		}
		for (int i = 0; i <= 14; i++) {
			const float a = PI / 2 + PI * .58f + PI * .84f * i / 14;
			o.push_back({ y + cosf(a) * r, z - apart + sinf(a) * r });
		}
		m.slab(screw ? DARK_CAST : CAST, o, x0, x1, .05f, { y, z });
		const int ribs = std::max(int((x1 - x0) / (screw ? .5f : .24f)), 2);
		for (int i = 1; i < ribs; i++) {
			Line rib = o;
			for (auto &each : rib)
				each = { y + (each[0] - y) * 1.09f, z + (each[1] - z) * 1.05f };
			const float x = x0 + (x1 - x0) * float(i) / float(ribs);
			m.slab(screw ? DARK_CAST : CAST, rib, x - .035f, x + .035f, .01f, { y, z });
		}
		for (float x : { x0, x1 }) // The lids, with the gears behind the front one.
			m.box(CAST, x - .06f, x + .06f, y - r * 1.12f, y + r * 1.12f, z - apart - r * 1.1f, z + apart + r * 1.1f, r * .8f, .03f);
		m.can(ALLOY, { x0 - .3f, y, z }, { x0, y, z }, r * .8f, .06f, 32);
		m.can(CAST, { at + .1f, y, z }, { x0 - .2f, y, z }, .2f, .03f);
	}
	m.belt({ big, small }, at, .3f);
	m.pulley(big, at, .34f, 1);
	m.pulley(small, at, .34f, 2);
}

// A 13B: iron plates between housings of aluminium, with everything that breathes on its right.
void rotary(Maker &m) {
	const float f = m.from(), t = m.to(), wide = float(m.spec.block.rotor_width) / m.B, pitch = m.pitch / m.B;
	const int count = m.spec.block.rotors;
	auto outline = [](float more) {
		Line o;
		for (int i = 0; i < 48; i++) { // Between an ellipse and a box.
			const float a = 2 * PI * i / 48, c = cosf(a), s = sinf(a);
			o.push_back({ (1.5f + more) * std::copysign(powf(fabsf(c), .72f), c), (1.2f + more) * std::copysign(powf(fabsf(s), .72f), s) });
		}
		return o;
	};
	for (int i = 0; i <= count; i++) { // The plates of iron.
		const float x0 = i ? (i - 1 - (count - 1) / 2.0f) * pitch + wide / 2 : f, x1 = i < count ? (i - (count - 1) / 2.0f) * pitch - wide / 2 : t;
		m.slab(IRON, outline(0), x0, x1, .03f, { 0, 0 });
		for (float s : { -1.0f, 1.0f })
			m.box(IRON, x0 + .04f, x1 - .04f, -1.62f, -1.0f, s * .75f, s * 1.2f, .08f);
	}
	for (int i = 0; i < count; i++) {
		const float x = (i - (count - 1) / 2.0f) * pitch;
		m.slab(CAST, outline(-.03f), x - wide / 2 + .01f, x + wide / 2 - .01f, .015f, { 0, 0 });
		for (float s : { -1.0f, 1.0f })
			m.slab(CAST, outline(.03f), x + s * wide * .34f - .03f, x + s * wide * .34f + .03f, .01f, { 0, 0 });
		m.box(CAST, x - .22f, x + .22f, -.42f, .42f, 1.1f, 1.24f, .15f, .03f); // Around the plugs
		for (float y : { -.21f, .21f }) {
			m.can(WHITE, { x, y, 1.2f }, { x, y, 1.45f }, .07f, .01f, 14);
			m.can(STEEL, { x, y, 1.2f }, { x, y, 1.28f }, .11f, .02f, 6);
			const float up = y > 0 ? 1 : 0;
			m.pipe(RUBBER, { { { x, y, 1.42f }, .06f }, { { x, y, 1.62f }, .055f }, { { x - .15f, y + .5f, 1.72f }, .04f }, { { f + .3f, 1.3f + .1f * up, 1.6f - .1f * i }, .04f }, { { f + .1f, 1.75f, 1.35f - .12f * i - .24f * up }, .04f } }, 8);
		}
	}
	for (int i = 0; i < 16; i++) { // The long bolts that hold all of it together.
		const float a = 2 * PI * (i + .5f) / 16;
		m.bolt({ t, 1.34f * std::copysign(powf(fabsf(cosf(a)), .72f), cosf(a)), 1.05f * std::copysign(powf(fabsf(sinf(a)), .72f), sinf(a)) }, X, .055f);
	}
	m.box(CAST, f - .3f, t + .02f, -1.7f, -1.6f, -1.3f, 1.3f, .03f, .01f);
	m.slab(PLASTIC, { { -1.7f, -1.25f }, { -1.7f, 1.25f }, { -2.05f, 1.2f }, { -2.15f, 1.05f }, { -2.15f, -1.05f }, { -2.05f, -1.2f } }, f - .28f, t, .05f, { -1.9f, 0 });
	// In front: the cover, the water pump on it, and the sensor that tells where the shaft is.
	m.slab(CAST, outline(-.12f), f - .3f, f - .01f, .06f, { 0, 0 });
	m.box(CAST, f - .32f, f + .1f, .95f, 1.75f, -.75f, .75f, .25f, .08f);
	m.can(CAST, { f - .1f, 1.1f, -.95f }, { f - .1f, 2.05f, -.95f }, .16f, .02f);
	m.can(PLASTIC, { f - .1f, 2.05f, -.95f }, { f - .1f, 2.35f, -.95f }, .28f, .06f);
	const float at = m.body.pulley_x / m.B;
	const std::vector<Maker::Wheel> wheels{ { 0, 0, .62f }, { 1.3f, 0, .55f }, { 1.0f, 1.45f, .26f } };
	m.belt(wheels, at, .16f);
	m.pulley(wheels[1], at, .2f, -1.5f);
	m.pulley(wheels[2], at, .2f, -3);
	m.can(CAST, { at, 1.3f, 0 }, { f - .3f, 1.3f, 0 }, .26f);
	m.can(CAST, { at + .15f, 1.0f, 1.45f }, { at + 1.1f, 1.0f, 1.45f }, .48f, .08f);
	m.can(DARK_CAST, { at + .3f, 1.0f, 1.45f }, { at + .9f, 1.0f, 1.45f }, .495f, .01f);
	fan(m, 1.3f, 0, 1.7f, 7, -1.5f, PLASTIC);
	// The oil filter stands on top at the back, and the filler neck in the middle.
	m.can(CAST, { t - .3f, 1.35f, .55f }, { t - .3f, 1.75f, .55f }, .28f);
	m.can({ .02f, .05f, .22f, .4f, 0, 0 }, { t - .3f, 1.75f, .55f }, { t - .3f, 2.6f, .55f }, .37f, .07f);
	m.pipe(IRON, { { { 0, 1.35f, .75f }, .16f }, { { 0, 1.8f, .85f }, .16f }, { { 0, 2.3f, 1.0f }, .17f } }, 16);
	m.oil_cap(PLASTIC, 0, 2.3f, 1.0f);
	// Two pipes for each rotor come up from the ports on the right, over the top and into the chamber.
	for (int i = 0; i < 2 * count; i++) {
		const float x = (i - (2 * count - 1) / 2.0f) * .62f;
		m.pipe(CAST, { { { x, .55f, -1.05f }, .2f }, { { x, .7f, -1.5f }, .2f }, { { x, 1.3f, -1.75f }, .21f }, { { x * .97f, 2.1f, -1.5f }, .22f }, { { x * .95f, 2.42f, -.9f }, .23f }, { { x * .95f, 2.45f, -.4f }, .24f } }, 18);
	}
	m.box(CAST, f + .1f, t - .1f, .3f, .85f, -1.32f, -1.05f, .1f);
	m.box(CAST, f + .15f, t - .1f, 2.12f, 2.78f, -.75f, .3f, .22f, .12f);
	if (has_blower(m))
		blower(m, f + .1f, t - .1f, 3.4f, -.22f);
	if (has_turbo(m))
		m.text(CAST, "TURBO", { 0, 2.78f, -.22f }, X, BACK, .34f);
	m.can(CAST, { f + .2f, 2.45f, -.22f }, { f - .1f, 2.45f, -.22f }, .36f);
	m.can(ALLOY, { f - .1f, 2.45f, -.22f }, { f - .45f, 2.45f, -.22f }, .32f);
	m.clamp({ f - .56f, 2.45f, -.22f }, X, .31f);
	if (!has_turbo(m)) { // A pipe for each rotor, until they meet.
		const V3 join{ t + .4f, -1.1f, -1.9f };
		for (int i = 0; i < count; i++) {
			const float x = (i - (count - 1) / 2.0f) * pitch, off = .3f * (i - (count - 1) / 2.0f);
			m.box(STEEL, x - .3f, x + .3f, -1.0f, -.45f, -1.3f, -1.05f, .1f);
			m.pipe(HOT_STEEL, { { { x, -.73f, -1.2f }, .24f }, { { x + .1f, -.75f, -1.7f - .12f * i }, .24f }, { { (x + join.x) / 2 + .2f, -.9f, -2.0f - .1f * i }, .24f }, { join + V3{ -.2f, .3f * off, off }, .24f }, { join + V3{ .2f, 0, 0 }, .25f } }, 16);
		}
		m.pipe(HOT_STEEL, { { join, .3f }, { join + V3{ .3f, 0, 0 }, .34f }, { join + V3{ .7f, 0, 0 }, .3f }, { join + V3{ 1.4f, -.1f, 0 }, .3f } }, 18);
		return;
	}
	// The turbo hangs low on the right, under the pipes.
	const Maker::Turbo u{ { 0, -.35f, -2.1f }, .52f, -1, -1, 0, false };
	for (int i = 0; i < count; i++) {
		const float x = (i - (count - 1) / 2.0f) * pitch;
		m.box(HOT_IRON, x - .3f, x + .3f, -1.0f, -.45f, -1.3f, -1.05f, .1f);
		m.pipe(HOT_IRON, { { { x, -.73f, -1.2f }, .26f }, { { x * .8f + .1f, -.72f, -1.5f }, .26f }, { { .34f, -.55f, -1.95f }, .28f } }, 16);
	}
	const V3 air = m.turbo(u);
	m.pipe(CAST, { { air, .2f }, { air + V3{ -.3f, .3f, -.5f }, .22f }, { air + V3{ -1.0f, .5f, -.6f }, .23f } }, 16);
}

// --- For what somebody makes on their own
// Through a scoop with flaps, on top of what is under it.
void kompressor(Maker &m) {
	m.block(CAST, CAST, .5f);
	m.head(CAST);
	m.timing(CAST, -.4f, .46f, .22f); // A chain runs in here, so it is metal.
	m.twin_cover(DARK_CAST, DARK_CAST);
	// A black lid hides most of it, and at its back the air filter is in it.
	const float y = m.d(), top = m.cam_y() + .5f, f = m.from() + .1f, t = m.to() - .1f;
	m.slab(PLASTIC, { { top - .5f, -.98f }, { top - .16f, -.95f }, { top, -.7f }, { top + .04f, 0 }, { top, .7f }, { top - .16f, .95f }, { top - .5f, .98f } }, f, t, .08f, { top - .25f, 0 });
	for (float z : { -.52f, .52f })
		m.box(CRACKLE, f + .2f, t - .2f, top - .06f, top + .05f, z - .05f, z + .05f, .03f, .02f);
	m.text(ALLOY, "KOMPRESSOR", { -.1f, top + .035f, 0 }, X, BACK, .36f);
	m.oil_cap(PLASTIC, f + .35f, top, -.68f);
	m.belts(-1, .8f, 1.2f);
	m.plenum(PLASTIC, 1, { .85f, 1.75f, .38f, .22f, .15f, .45f, 1 });
	// The supercharger is under the intake's pipes. Its air goes down to the cooler in the nose of the car and
	// comes back to the throttle.
	const float by = y - .85f, bz = 1.72f, bf = m.from() + .15f, bt = bf + 2.5f;
	blower(m, bf, bt, by, bz);
	m.can(CAST, { bt, by, bz }, { bt + .3f, by, bz }, .36f, .04f);
	m.clamp({ bt + .4f, by, bz }, X, .29f);
	m.pipe(PLASTIC, { { { bt + .45f, by, bz }, .29f }, { { bt + .85f, by + .05f, bz + .05f }, .3f }, { { bt + 1.15f, by + .4f, bz + .35f }, .31f }, { { bt + 1.2f, by + 1.0f, bz + .75f }, .32f } }, 20);
	m.pipe(ALLOY, { { { bf + .5f, by - .35f, bz }, .25f }, { { bf + .45f, by - .75f, bz + .1f }, .25f }, { { bf - .1f, by - .95f, bz + .35f }, .26f }, { { bf - .9f, by - .95f, bz + .45f }, .26f } }, 20);
	m.can(BRASS, { bt - .5f, by + .38f, bz + .45f }, { bt - .15f, by + .5f, bz + .5f }, .15f, .03f, 20); // What moves its flap
	m.cast_manifold(HOT_STEEL, -1, { .35f, y - .75f, -1.35f }, .4f, .19f);
	// The catalyst stands right behind the pipes.
	const V3 in{ .35f, y - .75f, -1.35f }, low{ 1.0f, -.2f, -1.45f };
	m.pipe(HOT_STEEL, { { in, .25f }, { in * .75f + low * .25f, .46f }, { in * .3f + low * .7f, .46f }, { low, .27f }, { low + V3{ .5f, -.5f, 0 }, .27f } }, 22);
	// Its oil filter is a paper one in an upright case.
	m.can(CAST, { t - .35f, y - .7f, .95f }, { t - .35f, y + .1f, 1.0f }, .3f, .04f);
	m.can(PLASTIC, { t - .35f, y + .1f, 1.0f }, { t - .35f, y + .32f, 1.01f }, .33f, .05f, 12);
}

// After a look under the bonnet of a real one, with the wide pipes that its owner has put on it.
void silvia(Maker &m) {
	constexpr Paint red{ .60f, .012f, .035f, .4f, 0, .15f }, grey{ .12f, .12f, .125f, .5f, .4f, .4f };
	m.block(IRON, IRON);
	m.head(CAST);
	m.timing(PLASTIC);
	const float y = m.d(), top = y + 1.5f, h = .86f, f = m.from() + .03f, t = m.to() - .03f;
	m.slab(red, { { y + .94f, -h }, { top - .2f, -h + .02f }, { top - .05f, -h + .12f }, { top, -.4f }, { top, .4f }, { top - .05f, h - .12f }, { top - .2f, h - .02f }, { y + .94f, h } }, f, t, .06f, { y + 1, 0 });
	m.box(red, f - .03f, t + .03f, y + .93f, y + 1.0f, -h - .05f, h + .05f, .02f, .01f);
	for (int i = 0; i < 6; i++)
		for (float s : { -1.0f, 1.0f })
			m.bolt({ f + .1f + (t - f - .2f) * i / 5, y + 1.0f, s * (h + .02f) }, { 0, 1, 0 }, .04f);
	// The grey lid over the plugs and their coils has grooves along it, and room for two texts. They are read
	// from the front of the car to its back.
	m.box(grey, f + .02f, t - .02f, top - .04f, top + .06f, -.4f, .4f, .04f, .03f);
	for (int i = 0; i < 9; i++) {
		const float z = -.32f + .08f * i;
		const bool letters = i > 1 && i < 7;
		m.box(grey, letters ? f + 1.55f : f + .06f, letters ? t - 1.45f : t - .06f, top + .04f, top + .09f, z - .022f, z + .022f, .015f, .01f);
	}
	for (int i = 0; i < 4; i++)
		for (float s : { -1.0f, 1.0f })
			m.bolt({ f + .3f + (t - f - .6f) * i / 3, top + .055f, s * .365f }, { 0, 1, 0 }, .035f);
	constexpr V3 INTAKE{ 0, 0, 1 };
	m.text(WHITE, "NISSAN", { f + .86f, top + .06f, 0 }, X * -1, INTAKE, .25f, .19f);
	m.text(WHITE, "TWIN CAM", { t - .78f, top + .06f, .13f }, X * -1, INTAKE, .18f, .17f);
	m.text(WHITE, "16VALVE", { t - .78f, top + .06f, -.13f }, X * -1, INTAKE, .18f, .17f);
	// Raised rooms for the air of the crankcase.
	m.box(red, f + .05f, f + 1.25f, top - .2f, top + .1f, .47f, .82f, .06f, .05f);
	m.box(red, t - 1.15f, t - .04f, top - .2f, top + .1f, -.82f, -.47f, .06f, .05f);
	m.oil_cap({ .02f, .05f, .38f, .3f, .6f, 0 }, f + .5f, top - .02f, -.62f); // A blue one of its owner.
	// The cover of the belt is ribbed, and the exhaust's camshaft turns the sensor on it.
	const float front = m.from() - .24f, cy = m.cam_y(), cz = m.cam_z();
	for (int i = 0; i < 9; i++)
		m.box(PLASTIC, front - .035f, front + .02f, cy - .42f + .075f * i, cy - .385f + .075f * i, -cz - .3f, cz + .3f, .012f, .01f);
	m.can(CAST, { front, cy - .05f, -cz }, { front - .16f, cy - .05f, -cz }, .4f, .04f);
	m.can(CAST, { front - .16f, cy - .05f, -cz }, { front - .3f, cy - .05f, -cz }, .3f, .04f);
	m.can(DARK_CAST, { front - .3f, cy - .05f, -cz }, { front - .33f, cy - .05f, -cz }, .1f, .01f, 20);
	for (int i = 0; i < 3; i++) {
		const float a = 2 * PI * i / 3 + .5f;
		m.bolt({ front - .16f, cy - .05f + cosf(a) * .35f, -cz + sinf(a) * .35f }, { -1, 0, 0 }, .05f);
	}
	m.belts(1);
	fan(m, y * .62f, -.1f, 1.5f, 7, 1.5f, PLASTIC);
	// A long flat box for the intake, with the throttle and a wide hose at its front.
	const Maker::Plenum box{ .95f, 1.75f, .42f, .22f, .1f, .42f, -1, true };
	m.plenum(CAST, 1, box);
	const float py = y + box.y + box.r * .8f, pf = m.at(0) - .4f;
	m.box(PLASTIC, -.05f, .75f, py - .02f, py + .025f, box.z - .2f, box.z + .2f, .02f, .01f);
	m.text(ALLOY, "ECCS", { .35f, py + .025f, box.z }, X * -1, INTAKE, .2f, .17f);
	m.pipe(RUBBER, { { { pf - .5f, y + box.y, box.z }, .32f }, { { pf - .9f, y + box.y, box.z }, .33f }, { { pf - 1.4f, y + box.y - .15f, box.z + .12f }, .33f }, { { pf - 1.9f, y + box.y - .4f, box.z }, .33f }, { { pf - 2.15f, y + box.y - .5f, box.z - .5f }, .33f }, { { pf - 2.2f, y + box.y - .5f, box.z - .9f }, .33f } }, 20);
	const Maker::Turbo u{ { .1f, y - .1f, -1.65f }, .42f, -1, -1, PI, true, true, false };
	m.cast_manifold(HOT_IRON, -1, u.at + V3{ .34f, .5f, .1f });
	m.turbo(u);
	// The air to the turbo comes through a black pipe from the front.
	const V3 in = u.at + V3{ -1.0f, 0, 0 };
	m.clamp(in, X, .3f);
	m.pipe(RUBBER, { { in + V3{ -.05f, 0, 0 }, .3f }, { in + V3{ -.35f, .08f, -.02f }, .32f }, { in + V3{ -.55f, .3f, -.05f }, .32f }, { in + V3{ -.75f, .45f, -.1f }, .31f } }, 20);
	m.pipe(CRACKLE, { { in + V3{ -.7f, .43f, -.09f }, .28f }, { in + V3{ -1.2f, .4f, -.2f }, .28f }, { in + V3{ -1.9f, .2f, -.4f }, .28f } }, 20);
	m.can(STEEL, in + V3{ -.72f, .435f, -.093f }, in + V3{ -.8f, .43f, -.11f }, .335f, .005f);
	// The hoses of the crankcase go around the back of the cover.
	m.pipe(RUBBER, { { { f + 1.2f, top - .02f, .75f }, .09f }, { { f + 1.5f, top + .05f, .95f }, .09f }, { { 0, top + .1f, 1.0f }, .09f }, { { t - .4f, top + .05f, .95f }, .09f }, { { t + .15f, top - .05f, .7f }, .09f }, { { t + .2f, top - .05f, -.6f }, .09f }, { { t - .1f, top - .2f, -1.1f }, .09f }, { { t - .7f, top - .5f, -1.3f }, .09f } }, 12);
	// The dipstick has a yellow ring.
	constexpr Paint yellow{ .75f, .45f, .01f, .4f, 0, 0 };
	const V3 stick{ f + .12f, y + 1.15f, -1.0f };
	m.pipe(STEEL, { { { f + .5f, .3f, -.65f }, .035f }, { { f + .25f, y * .6f, -.95f }, .035f }, { stick, .035f } }, 8);
	std::vector<Knot> ring;
	for (int i = 0; i <= 12; i++)
		ring.push_back({ stick + V3{ sinf(2 * PI * i / 12) * .1f, .1f - cosf(2 * PI * i / 12) * .1f, 0 }, .025f });
	m.pipe(yellow, ring, 8);
	m.filter(PLASTIC, .5f, .2f, 1);
}

// A big block of Chrysler's, all in orange, under a round air cleaner. After descriptions of real ones.
void magnum(Maker &m) {
	constexpr Paint orange{ .80f, .105f, .012f, .38f, 0, .25f }, tin{ .62f, .60f, .55f, .4f, .8f, .1f };
	const float w = std::max(m.swing / m.B + .05f, .62f), d = m.d(), f = m.from(), t = m.to();
	m.body.turn = -.62f; // From the front, and the side of the driver.
	crankcase(m, orange, 1.15f);
	m.oil_pan(orange, w, .35f);
	m.can(CAST, { t, .35f, 0 }, { t + .75f, .35f, 0 }, 1.65f, .1f, 40); // Where the gearbox starts.
	const float base = d + .94f, top = d + 1.42f;
	banks(m, [&](float s, int) {
		const float o = -s, from = m.from() + .05f, to = m.to() - .05f; // o is out, where the exhaust leaves.
		bank_block(m, orange);
		m.head(orange);
		// Pressed covers with a flat top and soft shoulders.
		m.slab(orange, { { base, -.6f }, { base + .2f, -.6f }, { top - .06f, -.5f }, { top, -.4f }, { top, .4f }, { top - .06f, .5f }, { base + .2f, .6f }, { base, .6f } }, from, to, .1f, { base + .1f, 0 });
		m.box(orange, from + .35f, to - .35f, top - .03f, top + .035f, -.3f, .3f, .03f, .025f);
		m.box(orange, from - .04f, to + .04f, base - .01f, base + .05f, -.7f, .7f, .02f, .01f);
		for (int i = 0; i < 4; i++)
			for (float z : { -.65f, .65f })
				m.bolt({ from + .15f + (to - from - .3f) * i / 3, base + .05f, z }, { 0, 1, 0 }, .045f);
		// Four ports, that end in one iron pipe. It grows to the back and turns down there.
		const float y = d + .38f;
		for (size_t i = 0; i < m.count(); i++) {
			const float x = m.at(i);
			m.box(HOT_IRON, x - .3f, x + .3f, y - .26f, y + .26f, o * .7f, o * .8f, .09f, .02f);
			for (float k : { -.21f, .21f })
				m.bolt({ x + k, y - k, o * .8f }, { 0, 0, o }, .05f);
			m.pipe(HOT_IRON, { { { x, y, o * .75f }, .22f }, { { x + .1f, y, o * 1.0f }, .22f }, { { x + .28f, y - .05f, o * 1.17f }, .22f }, { { x + .45f, y - .1f, o * 1.25f }, .2f } }, 16);
		}
		const float end = m.to();
		m.pipe(HOT_IRON, { { { m.at(0) + .3f, y - .04f, o * 1.2f }, .2f }, { { m.at(1), y - .08f, o * 1.27f }, .25f }, { { m.at(2), y - .1f, o * 1.3f }, .28f }, { { m.at(3), y - .12f, o * 1.32f }, .3f }, { { end - .02f, y - .35f, o * 1.45f }, .31f }, { { end + .12f, y - .8f, o * 1.75f }, .3f } }, 18);
		const V3 down{ 0, -.7071f, o * .7071f }, flange{ end + .12f, y - .8f, o * 1.75f };
		m.can(HOT_IRON, flange - down * .04f, flange + down * .1f, .42f, .02f);
		m.pipe(HOT_STEEL, { { flange + down * .08f, .3f }, { flange + down * .7f + V3{ .08f, 0, 0 }, .3f }, { flange + down * 1.6f + V3{ .35f, 0, 0 }, .3f }, { flange + down * 2.1f + V3{ .9f, 0, 0 }, .3f }, { flange + down * 2.2f + V3{ 1.7f, 0, 0 }, .3f } }, 18);
		for (size_t i = 0; i < m.count(); i++) { // The plugs.
			const float x = m.at(i) - .42f;
			m.can(STEEL, { x, d + .72f, o * .66f }, { x, d + .76f, o * .82f }, .1f, .01f, 6);
			m.can(RUBBER, { x, d + .76f, o * .8f }, { x, d + .85f, o * 1.12f }, .085f, .02f, 12);
		}
	});
	// Fills for the oil and the air of the crankcase.
	auto on = [&](int bank, V3 p) { const float a = m.body.layout.banks[size_t(bank)] * RAD; return leaning(a) * p; };
	m.can(CRACKLE, on(0, { f + .7f, top, 0 }), on(0, { f + .7f, top + .42f, 0 }), .3f, .06f);
	m.can(STEEL, on(1, { t - .7f, top, 0 }), on(1, { t - .7f, top + .1f, 0 }), .14f, .02f);
	// A pressed sheet closes the valley, and the iron intake stands on it with a pipe to each port.
	const float low = 1.75f, mid = 2.72f;
	m.box(tin, f + .1f, t - .1f, low - .1f, low, -.85f, .85f, .04f, .02f);
	for (size_t i = 0; i < m.count(); i++) {
		const int bank = m.body.layout.bank[i];
		const float x = m.at(i), s = bank ? -1.0f : 1.0f, z = s * 1.5f;
		m.pipe(orange, { { { x, 2.48f, z }, .29f }, { { x * .97f, 2.6f, s * 1.15f }, .27f }, { { x * .75f, 2.66f, s * .75f }, .27f }, { { x * .42f, 2.62f, s * .3f }, .28f } }, 16);
	}
	for (float s : { -1.0f, 1.0f })
		m.box(orange, f + .25f, t - .25f, 2.2f, 2.66f, s * 1.22f, s * 1.5f, .06f, .03f);
	m.box(orange, -.85f, .85f, 2.2f, mid + .1f, -.6f, .6f, .1f, .05f);
	m.can(orange, { f + .45f, 2.35f, 0 }, { f + .45f, 2.95f, 0 }, .34f, .05f); // The thermostat, and water to the radiator.
	m.pipe(RUBBER, { { { f + .45f, 2.9f, 0 }, .24f }, { { f + .3f, 3.1f, .05f }, .24f }, { { f - .2f, 3.2f, .2f }, .24f }, { { f - 1.5f, 3.15f, .5f }, .24f } }, 18);
	// The carburettor with its four barrels.
	const float c = mid + .1f, lid = c + .78f;
	m.box(PLASTIC, -.72f, .72f, c, c + .06f, -.58f, .58f, .06f, .01f);
	m.box(ALLOY, -.68f, .68f, c + .06f, c + .2f, -.55f, .55f, .06f, .02f);
	m.box(ALLOY, -.72f, .72f, c + .2f, c + .55f, -.62f, .62f, .1f, .04f);
	for (float s : { -1.0f, 1.0f }) // The rooms for its petrol.
		m.box(ALLOY, -.42f, .42f, c + .22f, c + .6f, s * .55f, s * .82f, .07f, .04f);
	m.can(ALLOY, { 0, c + .5f, 0 }, { 0, lid, 0 }, .58f, .02f);
	m.can(BRASS, { -.72f, c + .4f, .35f }, { -.86f, c + .4f, .35f }, .09f, .02f, 6);
	m.pipe(STEEL, { { { -.84f, c + .4f, .35f }, .045f }, { { -1.2f, c + .42f, .3f }, .045f }, { { f + .1f, c + .1f, -.55f }, .045f }, { { f - .12f, 1.6f, -1.15f }, .045f }, { { f + .2f, .5f, -w - .15f }, .045f } }, 8);
	m.can(CAST, { f + .3f, .35f, -w + .1f }, { f + .3f, .35f, -w - .45f }, .32f, .05f); // The pump that it comes from.
	m.pipe(STEEL, { { { .5f, c + .3f, .85f }, .03f }, { { 1.2f, c + .35f, .9f }, .03f }, { { t + .4f, c + .4f, .6f }, .03f } }, 8);
	// The air cleaner: a dish, the paper all around, a lid with a round plate, and two snorkels.
	m.can(orange, { 0, lid - .04f, 0 }, { 0, lid + .14f, 0 }, 1.55f, .05f, 56);
	m.can(WHITE, { 0, lid + .13f, 0 }, { 0, lid + .5f, 0 }, 1.42f, .01f, 56);
	m.turned(orange, { 0, lid + .46f, 0 }, { 0, lid + 1, 0 }, { { 0, 0 }, { 1.6f, 0 }, { 1.62f, .04f }, { 1.58f, .1f }, { 1.3f, .13f }, { 1.22f, .17f }, { 0, .17f } }, 56);
	const float plate = lid + .63f;
	m.can(ALLOY, { 0, plate - .01f, 0 }, { 0, plate + .03f, 0 }, 1.05f, .015f, 56);
	m.can(PLASTIC, { 0, plate + .02f, 0 }, { 0, plate + .04f, 0 }, .97f, .005f, 56);
	m.can(ALLOY, { 0, plate, 0 }, { 0, plate + .1f, 0 }, .09f, .02f, 6);
	m.text(WHITE, "440", { 0, plate + .04f, -.42f }, X, BACK, .46f, .17f);
	m.text(orange, "MAGNUM", { 0, plate + .04f, .4f }, X, BACK, .28f, .19f);
	for (float s : { -1.0f, 1.0f })
		m.in(Place{ { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 }, {} } * Place{ { cosf(.5f), 0, s * sinf(.5f) }, { 0, 1, 0 }, { -s * sinf(.5f), 0, cosf(.5f) }, {} }, [&] {
			m.box(orange, -2.45f, -1.35f, lid - .02f, lid + .36f, -.33f, .33f, .1f, .03f);
			m.box(HOLLOW, -2.46f, -2.44f, lid + .02f, lid + .32f, -.28f, .28f, .08f, .004f);
		});
	// The cover of the chain and the case of the water pump, which reaches across the front.
	m.slab(orange, { { -.4f, -.75f }, { -.4f, .75f }, { .3f, .85f }, { 1.5f, .6f }, { 1.5f, -.6f }, { .3f, -.85f } }, f - .18f, f + .02f, .04f, { .5f, 0 });
	m.box(orange, f - .22f, f + .05f, 1.0f, 1.62f, -1.45f, 1.45f, .28f, .06f);
	m.can(orange, { f - .32f, 1.3f, 0 }, { f, 1.3f, 0 }, .6f, .08f);
	// Its distributor is at the front and leans to the right, and the same shaft turns the oil pump below on the left.
	const V3 foot{ f - .02f, 1.75f, -.42f }, way = unit({ 0, .86f, -.5f }), cap = foot + way * 1.0f;
	m.can(orange, foot - way * .3f, foot + way * .1f, .2f);
	m.distributor(foot + way * .1f, way);
	for (size_t i = 0; i < m.count(); i++) {
		const int bank = m.body.layout.bank[i], row = int(i) / 2;
		const float o = bank ? -1.0f : 1.0f, x = m.at(i), h = top + .1f + .045f * float(row), z = o * (.42f + .07f * float(row));
		const V3 start = cap + V3{ .1f * float(row) - .15f, 0, o * .1f };
		std::vector<Knot> lead{ { start - way * .1f, .04f }, { start + way * .25f, .04f } };
		if (!bank) // Around the front of the intake to the other side.
			lead.push_back({ { f + .1f + .06f * float(row), 3.02f, .5f }, .04f });
		lead.push_back({ on(bank, { f + .35f, h + .06f, z - o * .2f }), .04f });
		if (row)
			lead.push_back({ on(bank, { (f + .4f + x) / 2, h, z }), .04f });
		lead.push_back({ on(bank, { x - .5f, h, z }), .04f });
		lead.push_back({ on(bank, { x - .43f, top - .15f, o * .85f }), .04f });
		lead.push_back({ on(bank, { x - .42f, d + .84f, o * 1.1f }), .04f });
		m.pipe(RUBBER, lead, 8);
	}
	m.can(CAST, { f + .15f, -.1f, w - .1f }, { f + .15f, -.1f, w + .35f }, .4f, .05f);
	m.can(orange, { f + .15f, -.1f, w + .3f }, { f + .15f, -.6f, w + 1.15f }, .4f, .08f);
	// One belt for the fan, the pump, the alternator on the right and the steering's pump on the left.
	const float at = m.body.pulley_x / m.B;
	const std::vector<Maker::Wheel> wheels{ { 0, 0, .75f }, { 1.3f, 0, .7f }, { .75f, -1.75f, .3f }, { .35f, 1.7f, .45f } };
	m.belt(wheels, at, .14f);
	m.pulley(wheels[1], at, .2f, 1.1f, PLASTIC);
	m.pulley(wheels[2], at, .18f, 2.5f);
	m.pulley(wheels[3], at, .18f, 1.6f, PLASTIC);
	m.can(CAST, { at + .14f, .75f, -1.75f }, { at + 1.2f, .75f, -1.75f }, .55f, .08f);
	m.can(PLASTIC, { at + .14f, .35f, 1.7f }, { at + .85f, .35f, 1.7f }, .42f, .08f);
	m.box(IRON, f - .1f, f + .1f, .62f, .85f, -1.7f, -.6f, .05f, .02f);
	m.box(IRON, f - .1f, f + .1f, .25f, .5f, .6f, 1.6f, .05f, .02f);
	fan(m, 1.3f, 0, 2.0f, 7, 1.1f, STEEL);
}

// Made up, after a picture of the car it is for: black covers with sharp edges, a red light along the middle, four bright
// pipes to each side, and a wide one beside them that takes the exhaust to the back.
void reprieve(Maker &m) {
	// Brighter than any lamp could make it, so it looks as if it glows.
	constexpr Paint light{ 3.0f, .10f, .07f, .5f, 0, 0 }, chrome{ .90f, .91f, .94f, .10f, 1, 0 }, shell{ .030f, .031f, .036f, .28f, .2f, .06f }, dark{ .075f, .078f, .088f, .4f, .8f, .2f };
	const float w = std::max(m.swing / m.B + .05f, .62f), d = m.d(), f = m.from(), t = m.to();
	m.body.pulley = .5f, m.body.wheel = .7f;
	m.body.turn = .85f;
	crankcase(m, dark, 1.05f);
	m.slab(dark, { { -.3f, -w }, { -.3f, w }, { -.7f, w * .8f }, { -.85f, w * .45f }, { -.85f, -w * .45f }, { -.7f, -w * .8f } }, f, t, .05f, { -.5f, 0 });
	const float base = d + .94f, top = d + 1.52f;
	banks(m, [&](float s, int) {
		const float o = -s, from = m.from(), to = m.to(); // o is out, where the exhaust leaves.
		bank_block(m, dark);
		m.head(dark, .95f);
		m.box(shell, from - .16f, from + .01f, .5f, top - .25f, -.8f, .8f, .2f, .05f); // What drives its camshafts.
		// A cover like a cut stone, with a step along its outside.
		m.slab(shell, { { base, s * .92f }, { base + .3f, s * .92f }, { top, s * .5f }, { top, o * .45f }, { base + .3f, o * 1.02f }, { base, o * 1.02f } }, from - .1f, to + .1f, .07f, { base + .15f, 0 });
		m.box(chrome, from + .1f, to - .1f, base + .05f, base + .11f, o * .98f, o * 1.05f, .02f, .01f);
		for (size_t i = 0; i <= m.count(); i++) { // Ribs across it, between the cylinders.
			const float x = from + .1f + (to - from - .2f) * i / m.count();
			m.box(dark, x - .05f, x + .05f, top - .05f, top + .05f, -.42f, .42f, .03f, .015f);
		}
		// Four short pipes to the turbo, which hangs low beside the block.
		const Maker::Turbo turbo{ { from + 1.0f, d - .45f, o * 1.65f }, .46f, o, -1, o * PI * .25f, false, false, false };
		m.cast_manifold(HOT_STEEL, o, turbo.at + V3{ .34f, .5f, o * .02f }, .38f, .2f);
		m.turbo(turbo, HOT_STEEL);
	});
	auto on = [&](int bank, V3 p) { return leaning(m.body.layout.banks[size_t(bank)] * RAD) * p; };
	// The spine: all the air waits in it.
	m.slab(shell, { { 1.75f, -.55f }, { 2.7f, -.8f }, { 3.22f, -.5f }, { 3.22f, .5f }, { 2.7f, .8f }, { 1.75f, .55f } }, f - .15f, t + .15f, .07f, { 2.6f, 0 });
	m.box(light, f - .05f, t + .05f, 3.2f, 3.30f, -.19f, .19f, .03f, .02f);
	for (float s : { -1.0f, 1.0f }) {
		m.box(shell, f - .1f, t + .1f, 3.2f, 3.36f, s * .2f, s * .3f, .02f, .015f);
		m.box(chrome, f + .1f, t - .1f, 2.92f, 3.02f, s * .62f, s * .74f, .02f, .015f);
	}
	for (float x : { f - .1f, t + .1f }) // The light turns down at both ends.
		m.box(light, x - .07f, x + .07f, 2.55f, 3.05f, -.19f, .19f, .03f, .02f);
	for (size_t i = 0; i < m.count(); i++) {
		const int bank = m.body.layout.bank[i];
		const float s = bank ? 1.0f : -1.0f, x = m.at(i);
		const V3 port = on(bank, { x, top - .04f, -s * .12f }), up = on(bank, { x, 1, 0 }) - V3{ x, 0, 0 };
		m.can(dark, port, port + up * .1f, .29f, .02f);
		m.pipe(chrome, { { { x, 2.85f, s * .6f }, .165f }, { { x, 3.10f, s * .92f }, .165f }, { { x, 3.28f, s * 1.35f }, .165f }, { port + up * .62f + V3{ 0, 0, -s * .1f }, .165f }, { port + up * .05f, .165f } }, 18);
	}
	for (int bank = 0; bank < 2; bank++) {
		const float s = bank ? 1.0f : -1.0f;
		const V3 hot = on(bank, { f + 1.0f + .82f, d - .45f, s * 1.65f }), cold = on(bank, { f + .62f, d - .1f, s * 1.95f });
		// Up beside the covers, straight back, and in again behind the engine.
		m.pipe(chrome, { { hot, .3f }, { hot + V3{ .3f, -.05f, s * .25f }, .32f }, { hot + V3{ .45f, .35f, s * 1.0f }, .33f }, { { hot.x + .55f, 1.35f, s * 3.62f }, .33f }, { { hot.x + 1.0f, 1.8f, s * 3.66f }, .33f }, { { t - .3f, 1.8f, s * 3.62f }, .33f }, { { t + .35f, 1.65f, s * 3.35f }, .33f }, { { t + 1.3f, 1.15f, s * 2.45f }, .33f }, { { t + 2.0f, 1.0f, s * 2.2f }, .34f } }, 24);
		m.can(dark, { t - .5f, 1.8f, s * 3.62f }, { t - .38f, 1.8f, s * 3.62f }, .38f, .02f);
		// And the squeezed air into the front of the spine.
		m.pipe(dark, { { cold, .22f }, { cold + V3{ -.35f, .35f, s * .1f }, .24f }, { { f - .55f, 1.7f, s * 1.7f }, .25f }, { { f - .55f, 2.3f, s * .8f }, .25f }, { { f - .1f, 2.45f, s * .3f }, .25f } }, 18);
	}
	m.can(dark, { t, .35f, 0 }, { t + .5f, .35f, 0 }, 1.25f, .1f, 8); // Where the gearbox starts.
}

// It lies across the car, on top of its own gearbox. All pipes are on its back, and the plugs on its front.
void mini(Maker &m) {
	constexpr Paint green{ .035f, .13f, .075f, .45f, 0, .4f }, yellow{ .75f, .45f, .01f, .4f, 0, 0 }, blue{ .02f, .05f, .22f, .4f, 0, 0 };
	const float y = m.d(), f = m.from(), t = m.to(), w = std::max(m.swing / m.B + .05f, .62f), low = -(m.swing / m.B + .1f);
	m.block(green, CAST);
	m.head(green);
	// A cover of pressed steel over the rockers, which two nuts hold.
	m.slim_cover(green, .5f, f + .15f, t - .15f);
	const float top = m.cam_y() + .36f;
	for (float x : { m.at(1) - .57f, m.at(2) + .57f }) {
		m.can(STEEL, { x, top - .02f, 0 }, { x, top + .06f, 0 }, .16f, .02f);
		m.can(STEEL, { x, top + .05f, 0 }, { x, top + .24f, 0 }, .09f, .02f, 6);
	}
	m.oil_cap(STEEL, t - .5f, top, 0);
	for (int i = 0; i < 5; i++)
		for (float s : { -1.0f, 1.0f })
			m.bolt({ f + .2f + (t - f - .4f) * i / 4, y + .95f, s * .57f }, { 0, 1, 0 }, .07f);

	// The gearbox is where others have their oil pan, with ribs all around and the axle behind it.
	const float deep = low - 1.15f, axle_y = low - .45f, axle_z = 1.75f;
	m.slab(CAST, { { -.4f, -w - .12f }, { -.4f, w + .12f }, { low * .8f, w + .45f }, { deep + .25f, w + .4f }, { deep, w + .15f }, { deep, -w - .05f }, { deep + .25f, -w - .3f }, { low * .8f, -w - .3f } }, f + .04f, t - .02f, .05f, { low, 0 });
	for (int i = 0; i < 7; i++) {
		const float x = f + .35f + (t - f - .7f) * i / 6;
		m.box(CAST, x - .03f, x + .03f, deep + .2f, -.45f, -w - .36f, -w - .2f, .02f, .01f);
		m.box(CAST, x - .03f, x + .03f, deep - .06f, deep + .05f, -w, w, .02f, .01f);
	}
	m.can(CAST, { -.75f, axle_y, axle_z }, { .75f, axle_y, axle_z }, .72f, .12f, 36);
	m.box(CAST, -.7f, .7f, axle_y - .5f, axle_y + .55f, w, axle_z, .1f, .04f);
	for (float s : { -1.0f, 1.0f }) {
		m.can(CAST, { s * .75f, axle_y, axle_z }, { s * 1.0f, axle_y, axle_z }, .42f, .04f);
		m.can(STEEL, { s * 1.0f, axle_y, axle_z }, { s * 1.2f, axle_y, axle_z }, .22f, .02f);
		m.can(RUBBER, { s * 1.2f, axle_y, axle_z }, { s * 1.5f, axle_y, axle_z }, .34f, .06f);
		m.can(STEEL, { s * 1.5f, axle_y, axle_z }, { s * 2.3f, axle_y, axle_z }, .13f, .02f, 20);
	}
	m.bolt({ -.9f, deep + .3f, -w - .28f }, { 0, 0, -1 }, .1f);
	// The clutch and the straight gears down to the gearbox are under one cover at the end.
	Line cover;
	for (int i = 0; i <= 12; i++) {
		const float a = PI * i / 12;
		cover.push_back({ .1f + sinf(a) * 1.25f, -cosf(a) * 1.25f });
	}
	for (int i = 0; i <= 8; i++) {
		const float a = PI * i / 8;
		cover.push_back({ low - .45f - sinf(a) * .75f, cosf(a) * .85f });
	}
	m.slab(CAST, cover, t - .02f, t + .42f, .07f, { -.4f, 0 });
	m.can(CAST, { t + .4f, .1f, 0 }, { t + .72f, .1f, 0 }, 1.02f, .12f, 40);
	m.can(CAST, { t + .7f, .1f, 0 }, { t + .85f, .1f, 0 }, .36f, .05f);
	for (int i = 0; i < 9; i++) {
		const float a = 2 * PI * i / 9 + .2f;
		m.bolt({ t + .72f, .1f + cosf(a) * .88f, sinf(a) * .88f }, { 1, 0, 0 }, .05f);
	}
	m.can(IRON, { t - 1.55f, .35f, -w - .42f }, { t + .02f, .35f, -w - .42f }, .37f, .05f); // The starter

	// The chain to the camshaft is under a small cover, and the fan is in front of the water pump.
	Line chain;
	for (int i = 0; i <= 8; i++) {
		const float a = PI * i / 8;
		chain.push_back({ -sinf(a) * .62f, -cosf(a) * .62f });
	}
	for (int i = 0; i <= 8; i++) {
		const float a = PI * i / 8;
		chain.push_back({ y * .5f + sinf(a) * .48f, .15f + cosf(a) * .5f });
	}
	m.slab(green, chain, f - .17f, f, .04f, { .4f, 0 });
	const float at = m.body.pulley_x / m.B, fy = y * .86f, dy = y * .82f, dz = -1.4f;
	const std::vector<Maker::Wheel> wheels{ { 0, 0, .57f }, { fy, 0, .4f }, { dy, dz, .32f } };
	m.belt(wheels, at, .13f);
	m.pulley(wheels[1], at, .17f, 1.4f, green);
	m.pulley(wheels[2], at, .17f, 1.8f, PLASTIC);
	m.can(green, { at + .05f, fy, 0 }, { f, fy, 0 }, .3f);
	fan(m, fy, 0, 1.35f, 6, 1.4f, yellow);
	m.can(PLASTIC, { at + .15f, dy, dz }, { at + 1.95f, dy, dz }, .4f, .05f); // The dynamo
	m.can(CAST, { at + .13f, dy, dz }, { at + .3f, dy, dz }, .42f, .03f);
	m.can(CAST, { at + 1.85f, dy, dz }, { at + 2.0f, dy, dz }, .41f, .03f);
	for (float x : { at + .3f, at + 1.75f })
		m.box(green, x, x + .1f, dy - .55f, dy - .3f, dz + .05f, -.5f, .02f, .01f);
	// Water leaves the head above the fan.
	m.can(green, { f + .32f, y + .9f, 0 }, { f + .32f, y + 1.12f, 0 }, .27f, .04f);
	m.pipe(CAST, { { { f + .32f, y + 1.08f, 0 }, .2f }, { { f + .28f, y + 1.32f, 0 }, .21f }, { { f + .05f, y + 1.45f, -.05f }, .19f }, { { f - .2f, y + 1.45f, -.1f }, .18f } }, 18);
	m.clamp({ f - .3f, y + 1.45f, -.12f }, X, .19f);
	m.pipe(RUBBER, { { { f - .25f, y + 1.45f, -.12f }, .19f }, { { f - .6f, y + 1.45f, -.2f }, .19f }, { { f - .95f, y + 1.38f, -.45f }, .19f } }, 18);

	// The plugs lean out of the front of the head. The distributor stands between them, with its coil on the dynamo.
	const V3 foot{ .45f, y * .42f, -w - .02f }, lean = unit({ 0, .72f, -.7f });
	m.distributor(foot, lean);
	m.can(CAST, foot - lean * .3f, foot + lean * .05f, .16f);
	const V3 cap = foot + lean * .72f, out = unit({ 0, .45f, -.9f });
	for (size_t i = 0; i < m.count(); i++) {
		const V3 plug{ m.at(i) + (i % 2 ? -.1f : .1f), y + .42f, -.7f };
		m.can(STEEL, plug, plug + out * .16f, .12f, .02f, 6);
		m.can(WHITE, plug + out * .14f, plug + out * .4f, .065f, .02f, 14);
		m.can(PLASTIC, plug + out * .34f, plug + out * .6f, .09f, .02f, 14);
		const V3 end = plug + out * .6f, in = cap + V3{ (float(i) - 1.5f) * .11f, .02f, .05f };
		m.pipe(RUBBER, { { end, .04f }, { end + out * .22f + V3{ 0, -.05f, 0 }, .04f }, { (end + in) * .5f + V3{ 0, -.05f, -.38f }, .04f }, { in + lean * .35f, .04f }, { in, .04f } }, 8);
	}
	const V3 coil{ at + .75f, dy + .57f, dz };
	m.can(ALLOY, coil, coil + X * .85f, .2f, .04f);
	m.can(PLASTIC, coil + X * .85f, coil + X * 1.02f, .18f, .04f);
	m.pipe(RUBBER, { { coil + X * 1.02f, .04f }, { coil + V3{ 1.4f, .05f, -.05f }, .04f }, { cap + lean * .4f, .04f }, { cap, .04f } }, 8);
	// The oil filter hangs across the front, and the dipstick is next to it.
	const V3 filter{ t - 1.05f, y * .62f, -.62f };
	m.can(green, filter, filter + V3{ 0, .02f, -.3f }, .34f, .04f);
	m.can(blue, filter + V3{ 0, .02f, -.28f }, filter + V3{ 0, -.05f, -1.35f }, .38f, .1f);
	m.can(STEEL, filter + V3{ 0, -.05f, -1.34f }, filter + V3{ 0, -.055f, -1.42f }, .1f, .01f, 6);
	const V3 stick{ -.35f, y - .15f, -.95f };
	m.pipe(STEEL, { { { -.35f, .4f, -w + .05f }, .03f }, { { -.35f, y * .5f, -w - .12f }, .03f }, { stick, .03f } }, 8);
	std::vector<Knot> ring;
	for (int i = 0; i <= 12; i++)
		ring.push_back({ stick + V3{ sinf(2 * PI * i / 12) * .09f, .09f - cosf(2 * PI * i / 12) * .09f, 0 }, .022f });
	m.pipe(STEEL, ring, 8);

	// Two cylinders share each intake port, and a pipe joins the two sides.
	const float port = y + .42f, cz = 1.62f, cy = port + .22f;
	for (float s : { -1.0f, 1.0f }) {
		const float x = s * (m.at(3) + m.at(2)) / 2;
		m.box(CAST, x - .36f, x + .36f, port - .24f, port + .27f, .7f, .82f, .09f, .02f);
		m.pipe(CAST, { { { x, port, .76f }, .25f }, { { x, port + .08f, 1.0f }, .26f }, { { x, cy, 1.32f }, .28f } }, 20);
		m.box(CAST, x - .4f, x + .4f, cy - .3f, cy + .3f, 1.3f, 1.37f, .1f, .015f);
		// An SU: the bell on top holds a piston that the air lifts.
		m.can(CAST, { x, cy, 1.37f }, { x, cy, 2.08f }, .31f, .03f);
		m.box(CAST, x - .27f, x + .27f, cy - .42f, cy + .3f, cz - .27f, cz + .27f, .08f, .03f);
		m.turned(ALLOY, { x, cy + .26f, cz }, { x, cy + 1.6f, cz }, { { 0, 0 }, { .4f, 0 }, { .42f, .03f }, { .42f, .1f }, { .38f, .13f }, { .38f, .42f }, { .33f, .52f }, { .17f, .6f }, { .14f, .66f }, { .14f, 1.1f }, { .12f, 1.13f }, { 0, 1.13f } }, 32);
		m.can(BRASS, { x, cy + 1.38f, cz }, { x, cy + 1.5f, cz }, .11f, .02f, 6);
		m.can(BRASS, { x, cy - .4f, cz }, { x, cy - .68f, cz }, .09f, .02f, 6);
		// The room with its float, and the pipe with petrol.
		const float fx = x + .56f;
		m.can(CAST, { fx, cy - .45f, cz }, { fx, cy + .3f, cz }, .25f, .04f);
		m.can(ALLOY, { fx, cy + .3f, cz }, { fx, cy + .4f, cz }, .27f, .03f);
		m.box(CAST, x, fx, cy - .42f, cy - .28f, cz - .08f, cz + .08f, .03f, .01f);
		m.can(BRASS, { fx, cy + .4f, cz }, { fx, cy + .5f, cz }, .07f, .01f, 6);
		// A short flare instead of an air filter.
		m.turned(ALLOY, { x, cy, 2.06f }, { x, cy, 3.0f }, { { .3f, 0 }, { .3f, .25f }, { .34f, .38f }, { .45f, .47f }, { .5f, .48f }, { .43f, .46f }, { .28f, .3f }, { .27f, .1f }, { 0, .1f } }, 32);
	}
	const float ix = (m.at(3) + m.at(2)) / 2;
	m.pipe(CAST, { { { -ix, port + .1f, 1.08f }, .13f }, { { 0, port + .12f, 1.08f }, .13f }, { { ix, port + .1f, 1.08f }, .13f } }, 14);
	m.pipe(RUBBER, { { { ix + .56f, cy + .48f, cz }, .045f }, { { ix + .3f, cy + .75f, cz - .5f }, .045f }, { { 0, cy + .7f, cz - .55f }, .045f }, { { -ix + .4f, cy + .7f, cz - .45f }, .045f }, { { -ix + .56f, cy + .48f, cz }, .045f } }, 8);
	m.can(STEEL, { -ix - .45f, cy - .12f, 1.46f }, { ix + .45f, cy - .12f, 1.46f }, .035f, .005f, 10); // Opens both throttles.

	// Three pipes under them: one for each end, and one for the two cylinders in the middle.
	const V3 join{ .1f, low - .1f, 2.75f };
	for (int i = 0; i < 3; i++) {
		const float s = float(i - 1), x = s * (m.at(3) + .12f);
		m.box(STEEL, x - .27f, x + .27f, port - .3f, port + .14f, .7f, .79f, .08f, .01f);
		m.pipe(HOT_STEEL, { { { x, port - .08f, .76f }, .2f }, { { x, port - .16f, 1.05f }, .2f }, { { x * .96f, port - .6f, 1.32f }, .2f }, { { x * .7f, y * .5f, 1.6f + .08f * fabsf(s) }, .2f }, { { join.x + s * .3f, .1f, 2.3f }, .2f }, { join + V3{ s * .2f, .25f, -.12f }, .2f } }, 18);
	}
	m.pipe(HOT_STEEL, { { join + V3{ 0, .3f, -.14f }, .36f }, { join, .36f }, { join + V3{ 0, -.35f, .2f }, .25f }, { join + V3{ 0, -.75f, .6f }, .25f }, { join + V3{ 0, -.85f, 1.3f }, .25f } }, 20);
}

void scoop(Maker &m, float x, float y, float z) {
	m.box(CAST, x - .55f, x + .55f, y, y + .25f, z - .6f, z + .6f, .08f, .03f);
	m.slab(ALLOY, { { y + .25f, z - .62f }, { y + .8f, z - .72f }, { y + .95f, z - .6f }, { y + .95f, z + .6f }, { y + .8f, z + .72f }, { y + .25f, z + .62f } }, x - .75f, x + .5f, .05f, { y + .6f, z });
	for (float s : { -.42f, 0.0f, .42f })
		m.can(HOLLOW, { x - .79f, y + .6f, z + s }, { x - .74f, y + .6f, z + s }, .19f, .01f, 24);
}
void plain(Maker &m) {
	const bool turbo = has_turbo(m), trumpets = m.spec.intake.kind == IntakeKind::Trumpets;
	m.block(IRON, PLASTIC);
	m.head(CAST);
	m.timing(PLASTIC);
	m.twin_cover(RED, PLASTIC);
	m.oil_cap(PLASTIC, m.from() + .4f, m.cam_y() + .33f, .55f);
	m.belts(1);
	m.filter(PLASTIC, m.at(0), .1f, 1);
	if (trumpets)
		for (size_t i = 0; i < m.count(); i++) {
			const V3 end{ m.at(i), m.d() + .8f, 1.5f };
			m.pipe(CAST, { { { m.at(i), m.d() + .45f, .72f }, .24f }, { { m.at(i), m.d() + .58f, 1.1f }, .24f }, { end, .24f } }, 18);
			trumpet(m, end, end + V3{ 0, .35f, .75f }, .24f);
		}
	else
		m.plenum(CAST, 1, {});
	if (has_blower(m)) { // It hangs beside the block, under the pipes that it fills.
		const float y = m.d() - .75f, z = 1.75f;
		blower(m, m.from() + .1f, std::min(m.to() - .1f, m.from() + 3.6f), y, z);
		if (m.spec.turbo.kind == Charger::Centrifugal)
			m.pipe(ALLOY, { { { m.from() + .55f, y + .55f, z + .5f }, .26f }, { { m.from() + .5f, y + .9f, z + .55f }, .26f }, { { m.from() - .2f, m.d() + .3f, z + .3f }, .27f }, { { m.from() - .25f, m.d() + .55f, z }, .27f } }, 18);
		else
			for (float x : { m.from() + .5f, std::min(m.to() - .5f, m.from() + 3.1f) })
				m.can(CAST, { x, y + .3f, z }, { x, m.d() + .3f, z }, .27f);
	}
	if (turbo) {
		const float r = .42f * float(std::sqrt(m.spec.turbo.size));
		const bool twin = m.spec.turbo.shafts > 1;
		// Two of them share the row, one behind the other.
		for (float x : twin ? std::vector<float>{ m.from() + .9f, std::max(m.to() - .8f, m.from() + 3.0f) } : std::vector<float>{ .1f }) {
			const Maker::Turbo t{ { x, m.d() - .15f, -1.6f }, r };
			if (!twin || x < m.from() + 1)
				m.cast_manifold(HOT_IRON, -1, t.at + V3{ .34f, .45f, .1f });
			m.turbo(t);
		}
	} else {
		m.headers(HOT_STEEL, -1, .19f, { { .3f, m.d() - 1.3f, -1.35f } }, { 1.0f, -.7f, -1.2f });
	}
}
void plain_vee(Maker &m) {
	const float half = m.body.layout.banks[1], w = std::max(m.swing / m.B + .05f, .62f), d = m.d();
	const bool flat = half > 80, turbo = has_turbo(m), blown = has_blower(m) && m.spec.turbo.kind != Charger::Centrifugal, trumpets = m.spec.intake.kind == IntakeKind::Trumpets;
	if (flat)
		m.body.cut = { 0, 1, 0 }, m.body.cut_top = true;
	crankcase(m, CAST);
	m.oil_pan(PLASTIC, w, .3f);
	// Where the pipes of both sides come together, over the middle.
	const float a = half * RAD, port = (d + .45f) * cosf(a) + .74f * sinf(a), top = flat ? 1.9f : (d + 1.35f) * cosf(a) + .9f * sinf(a) + .25f;
	banks(m, [&](float s, int) {
		bank_block(m, CAST);
		m.head(CAST);
		m.timing(PLASTIC, -.3f, .4f, .2f);
		m.twin_cover(RED, PLASTIC);
		if (turbo) {
			const Maker::Turbo t{ { m.to() + .2f, d - .35f, -s * 1.6f }, .42f * float(std::sqrt(m.spec.turbo.size)), -s, 1, s > 0 ? PI * .25f : -PI * .25f, false, false, false };
			m.cast_manifold(HOT_IRON, -s, { m.to() - .15f, d, -s * 1.35f });
			m.turbo(t);
		} else {
			m.headers(HOT_STEEL, -s, .19f, { { .2f, d - 1.1f, -s * 1.3f } }, { m.to() + .5f, flat ? d - 1.3f : -.3f, -s * 1.3f });
		}
	});
	for (size_t i = 0; i < m.count(); i++) {
		const float s = m.body.layout.bank[i] ? 1.0f : -1.0f, x = m.at(i), z = s * std::max((d + .45f) * sinf(a) - .74f * cosf(a), .1f), in = s * std::min(fabsf(z), .5f);
		m.pipe(CAST, { { { x, port, z }, .23f }, { { x, port + .3f, z * .97f }, .23f }, { { x, (port + top) / 2 + .15f, (z + in) / 2 }, .23f }, { { x, top, in }, .23f } }, 18);
		if (trumpets)
			trumpet(m, { x, top, in }, { x, top + .75f, in }, .22f);
	}
	if (trumpets) {
		m.box(CAST, m.from() + .1f, m.to() - .1f, top - .06f, top + .06f, -.78f, .78f, .05f, .02f);
	} else {
		m.box(CAST, m.from() + .2f, m.to() - .1f, top - .2f, top + .45f, -.75f, .75f, .22f, .12f);
		if (blown) {
			const float y = top + 1.0f, x0 = m.from() + .1f, x1 = std::max(m.to() - .2f, x0 + 1.6f);
			blower(m, x0, x1, y, 0);
			scoop(m, (x0 + x1) / 2, y + .5f, 0);
		} else {
			m.can(ALLOY, { m.from() + .25f, top + .12f, 0 }, { m.from() - .2f, top + .12f, 0 }, .31f);
			m.clamp({ m.from() - .3f, top + .12f, 0 }, X, .3f);
		}
	}
	if (has_blower(m) && !blown) {
		const float y = flat ? 1.6f : d * .95f, z = flat ? 1.6f : 1.5f, x = m.from() - .85f;
		blower(m, 0, 0, y, z, 1, .9f);
		m.pipe(ALLOY, { { { x, y + .3f, z + .5f }, .27f }, { { x, y + .8f, z + .5f }, .27f }, { { m.from() - .5f, top - .1f, z * .7f }, .28f }, { { m.from() - .4f, top + .12f, 0 }, .28f } }, 18);
	}
	const float at = m.body.pulley_x / m.B;
	const std::vector<Maker::Wheel> wheels{ { 0, 0, .57f }, { 1.1f, flat ? .9f : 1.35f, .22f } };
	m.belt(wheels, at, .17f);
	m.pulley(wheels[1], at, .2f, 2.5f);
	m.can(CAST, { at + .14f, wheels[1].y, wheels[1].z }, { at + .95f, wheels[1].y, wheels[1].z }, .4f, .06f);
}
// A two stroke that breathes through its crankcase: no camshafts, a carburettor and a chamber for each cylinder.
void ported(Maker &m) {
	const EngineLayout &l = m.body.layout;
	const bool turbo = has_turbo(m), chambers = std::any_of(m.spec.exhaust.begin(), m.spec.exhaust.end(), [](const ExhaustPart &p) { return p.kind == ExhaustPart::Chamber; });
	const float d = m.d(), room = std::max(m.swing / m.B + .12f, .7f), knee = std::min(room * .95f, d * .55f);
	const bool flat = m.vee && l.banks[1] > 80;
	if (flat)
		m.body.cut = { 0, 1, 0 }, m.body.cut_top = true;
	m.body.turn = m.vee ? .75f : PI + .7f; // From where one sees the pipes.
	m.can(CAST, { m.from(), 0, 0 }, { m.to(), 0, 0 }, room, .1f, 40);
	for (size_t i = 0; i <= m.count(); i++) {
		const float x = std::clamp(m.from() + (m.to() - m.from()) * float(i) / float(m.count()), m.from() + .05f, m.to() - .05f);
		m.can(CAST, { x - .05f, 0, 0 }, { x + .05f, 0, 0 }, room + .07f, .02f, 40);
	}
	m.box(CAST, m.to() - .1f, m.to() + 1.0f, -room * .8f, room * .5f, -room * .9f, room * .9f, .3f, .08f); // The gearbox.
	int number = 0;
	const int all = int(m.count());
	auto side = [&](float s, int) {
		const float s_ = m.vee ? s : 1;
		for (size_t i = 0; i < m.count(); i++, number++) {
			const float x = m.at(i);
			m.can(DARK_CAST, { x, knee * .6f, 0 }, { x, d, 0 }, .55f, .02f, 36);
			m.box(CAST, x - .56f, x + .56f, knee - .05f, knee + .08f, -.68f, .68f, .1f, .02f);
			for (float h = knee + .22f; h < d - .04f; h += .115f)
				m.box(DARK_CAST, x - .56f, x + .56f, h, h + .04f, -.78f, .78f, .3f, .012f);
			for (int k = 0; k < 5; k++)
				m.box(CAST, x - .55f, x + .55f, d + .03f + .11f * float(k), d + .075f + .11f * float(k), -.74f + .06f * float(k), .74f - .06f * float(k), .3f, .012f);
			m.can(CAST, { x, d, 0 }, { x, d + .5f, 0 }, .42f, .04f, 32);
			m.can(WHITE, { x, d + .48f, 0 }, { x, d + .72f, 0 }, .075f, .01f, 14);
			m.can(PLASTIC, { x, d + .66f, 0 }, { x, d + .92f, 0 }, .11f, .03f, 16);
			for (float a : { -.42f, .42f })
				for (float b : { -.5f, .5f })
					m.bolt({ x + a, d + .5f, b * .8f }, { 0, 1, 0 }, .05f);
			// The leaves in their box, the carburettor and its trumpet or the pipe to the others.
			const float y = knee + .25f;
			m.box(CAST, x - .36f, x + .36f, y - .3f, y + .3f, s_ * .5f, s_ * .95f, .08f, .03f);
			m.clamp({ x, y, s_ * 1.05f }, { 0, 0, s_ }, .28f);
			m.can(ALLOY, { x, y, s_ * 1.15f }, { x, y, s_ * 1.75f }, .29f, .04f);
			m.can(ALLOY, { x, y - .45f, s_ * 1.45f }, { x, y + .55f, s_ * 1.45f }, .22f, .04f);
			if (m.spec.intake.kind == IntakeKind::Trumpets)
				trumpet(m, { x, y, s_ * 1.72f }, { x, y, s_ * 2.35f }, .27f);
			else
				m.can(PLASTIC, { x, y, s_ * 1.72f }, { x, y, s_ * 2.0f }, .3f);
			if (!chambers)
				continue;
			// Real ones are about twice as long. Their bellies lie side by side below and behind it.
			const float out = -s_, port = (d + knee) / 2 - .05f;
			const float bank = m.vee ? l.banks[size_t(s_ > 0 ? 0 : 1)] * RAD : 0;
			const Place back = leaning(-bank);
			const int place = m.vee ? int(i) : int(i), row = place % 2, high = place / 2;
			// Where it lies, said upright, and turned back into this bank.
			const float lies = m.vee ? (s_ > 0 ? -1.0f : 1.0f) : -1.0f;
			const float zz = lies * (m.vee ? 1.0f + 1.5f * float(row) : all < 3 ? 1.1f + 1.55f * float(place) : 1.0f + 1.55f * float(row)), yy = -room - .45f + 1.5f * float(all < 3 || m.vee ? 0 : high) - (m.vee ? 1.5f * float(high) : 0);
			const float end = m.to() + 1.2f;
			auto at_ = [&](float px, float py, float pz) { return back * V3{ px, py, pz }; };
			const V3 leaves{ x, port, out * .72f }, turned{ x - .1f, port - .1f, out * 1.35f };
			m.can(HOT_STEEL, leaves, { x, port, out * .9f }, .38f, .02f);
			m.pipe(HOT_STEEL, { { leaves, .3f }, { turned, .31f }, { at_(m.from() - .1f + .2f * float(place % 2), yy + .55f, zz), .34f }, { at_(m.from() + .8f, yy, zz), .42f }, { at_(m.from() + 2.4f, yy, zz), .68f }, { at_(m.from() + 3.3f, yy, zz), .7f }, { at_(std::max(end, m.from() + 4.4f), yy, zz), .22f }, { at_(std::max(end, m.from() + 4.4f) + .5f, yy + .1f, zz), .17f } }, 22);
			const float from = std::max(end, m.from() + 4.4f) + .4f;
			m.can(ALLOY, at_(from, yy + .1f, zz), at_(from + 1.9f, yy + .4f, zz), .36f, .05f);
			m.can(HOLLOW, at_(from + 1.89f, yy + .4f, zz), at_(from + 1.92f, yy + .405f, zz), .2f, .005f);
		}
		if (m.spec.intake.kind != IntakeKind::Trumpets)
			m.box(PLASTIC, m.from() + .1f, m.to() - .1f, knee - .15f, knee + .75f, s_ * 1.95f, s_ * 2.8f, .2f, .06f);
		if (!chambers && turbo) {
			const Maker::Turbo t{ { m.to() - .3f, d - .45f, -s_ * 1.6f }, .42f, -s_ };
			m.cast_manifold(HOT_IRON, -s_, t.at + V3{ .34f, .45f, -s_ * -.1f }, -.5f);
			m.turbo(t);
		} else if (!chambers) {
			m.headers(HOT_STEEL, -s_, .19f, { { .3f, d - 1.6f, -s_ * 1.35f } }, { m.to() + .8f, -.5f, -s_ * 1.3f }, -.5f);
		}
	};
	m.vee ? banks(m, side) : side(1, 0);
	if (has_blower(m)) {
		const float y = knee + .3f, z = m.vee ? 0 : 3.4f;
		blower(m, m.from() + .1f, std::max(m.to() - .1f, m.from() + 1.5f), m.vee ? d + (flat ? .3f : .2f) : y, z);
	}
}
// A star: finned cylinders around a round case, with the pipes behind them.
void radial(Maker &m) {
	const EngineLayout &l = m.body.layout;
	const size_t count = m.count();
	const float d = m.d(), f = m.from(), t = m.to(), around = float(count % 2 ? count : count / 2), apart = tanf(PI / around);
	const float room = std::max(m.swing / m.B + .1f, 1.3f), low = std::max(room - .1f, (m.L - m.R) / m.B - .45f);
	// One looks into it from the front, where the pulley is.
	m.body.cut = { -1, 0, 0 }, m.body.cut_top = true, m.body.turn = -1.0f;
	m.can(CAST, { f, 0, 0 }, { t, 0, 0 }, low + .12f, .08f, 48);
	m.can(DARK_CAST, { f - .3f, 0, 0 }, { f, 0, 0 }, low * .72f, .12f, 48);
	for (int i = 0; i < 12; i++)
		m.bolt({ f, cosf(PI / 6 * i) * low * .92f, sinf(PI / 6 * i) * low * .92f }, { -1, 0, 0 }, .05f);
	// Behind it the case that the air comes through, and around that the ring that the exhausts end in.
	const float back = t + .75f, ring = d + .1f;
	m.can(CAST, { t, 0, 0 }, { back, 0, 0 }, std::max(low * .95f, 1.45f), .12f, 48);
	for (size_t i = 0; i < count; i++)
		m.in(leaning(l.banks[size_t(l.bank[i])] * RAD), [&] {
			const float x = m.at(i), y = m.cam_y(), z = m.cam_z();
			m.can(DARK_CAST, { x, low - .1f, 0 }, { x, d, 0 }, .55f, .02f, 32);
			for (float h = low + .22f; h < d - .03f; h += .1f)
				m.can(DARK_CAST, { x, h, 0 }, { x, h + .035f, 0 }, std::min(.72f, h * apart * .97f), .008f, 32);
			m.box(CAST, x - .56f, x + .56f, d, d + .62f, -.62f, .62f, .1f, .03f);
			for (int k = 0; k < 5; k++)
				m.box(CAST, x - .64f, x + .64f, d + .06f + .11f * float(k), d + .095f + .11f * float(k), -.7f, .7f, .04f, .01f);
			for (float s : { -1.0f, 1.0f }) { // The valves under their lids, and the rods that push them.
				m.box(CAST, x - .36f, x + .36f, d + .55f, y, s * (z - .3f), s * (z + .3f), .1f, .03f);
				m.can(CRACKLE, { x - .4f, y, s * z }, { x + .4f, y, s * z }, .35f, .08f, 28);
				m.pipe(STEEL, { { { x - .6f, low, s * .16f }, .05f }, { { x - .6f, (low + y) / 2, s * .3f }, .05f }, { { x - .3f, y, s * (z - .12f) }, .05f } }, 10);
			}
			m.pipe(CAST, { { { t + .4f, low * .85f, .3f }, .2f }, { { t + .4f, (low + d) / 2, .5f }, .2f }, { { (t + x) / 2 + .35f, d + .05f, .75f }, .2f }, { { x + .3f, d + .32f, .66f }, .2f } }, 14);
			m.pipe(HOT_STEEL, { { { x + .2f, d + .3f, -.66f }, .19f }, { { x + .5f, d + .3f, -.82f }, .19f }, { { (x + back) / 2 + .4f, ring + .1f, -.7f }, .19f }, { { back, ring, -.5f }, .2f } }, 14);
		});
	std::vector<Knot> circle;
	for (int i = 0; i <= 40; i++)
		circle.push_back({ { back, cosf(2 * PI * i / 40) * ring, sinf(2 * PI * i / 40) * ring }, .25f });
	m.pipe(HOT_STEEL, circle, 14);
	if (has_blower(m)) // Between the crank and the pipes, where most of them had one.
		m.can(CAST, { back - .1f, 0, 0 }, { back + .2f, 0, 0 }, std::max(low * 1.1f, 1.7f), .1f, 48);
	if (has_turbo(m)) {
		m.pipe(HOT_STEEL, { { { back, -ring, 0 }, .25f }, { { back + .3f, -ring + .1f, 0 }, .25f }, { { back + .6f, -1.0f, .05f }, .28f } }, 16);
		m.turbo({ { back + .9f, -.6f, 0 }, .5f, -1, 1, 0, false, false });
	} else {
		m.pipe(HOT_STEEL, { { { back, -ring, 0 }, .25f }, { { back + .3f, -ring - .15f, 0 }, .27f }, { { back + 1.3f, -ring - .2f, 0 }, .27f } }, 16);
		m.can(ALLOY, { back, 0, 0 }, { back + .45f, 0, 0 }, .5f);
	}
}

} // namespace

EngineBody make_body(const EngineSpec &spec) {
	Maker m(spec);
	static const std::map<std::string, Making> all = {
		{ "lancia_delta_integrale", integrale }, { "volvo_240_turbo", red_block }, { "nissan_primera", primera }, { "nissan_laurel_c33", laurel },
		{ "subaru_impreza_wrx", impreza }, { "mitsubishi_lancer_evo", evo }, { "lancia_stratos", stratos }, { "toyota_celica_gt_four", celica },
		{ "toyota_mr2_turbo", mr2 }, { "porsche_944", transaxle }, { "red_bull_rb1", formula }, { "jeep_willys", willys },
		{ "gunk", wreck }, { "boss", truck }, { "mazda_rx7_fc", rotary }, { "mercedes_c180_kompressor", kompressor },
		{ "nissan_200sx", silvia }, { "dodge_charger_440", magnum }, { "mini_cooper_s", mini }, { "aris_reprieve", reprieve },
	};
	const auto found = all.find(spec.name);
	if (m.body.layout.star)
		radial(m);
	else if (spec.block.two_stroke && spec.block.crankcase > 0)
		ported(m);
	else if (m.vee || spec.block.rotors > 0)
		(found != all.end() ? found->second : m.vee ? plain_vee : rotary)(m);
	else {
		m.here = leaning(m.body.layout.banks[0] * RAD);
		m.body.cut = { 0, m.here.z.y, m.here.z.z };
		if (m.body.layout.mirrored)
			m.here.z = m.here.z * -1;
		(found == all.end() ? plain : found->second)(m);
	}
	m.body.low = { 1e9f, 1e9f, 1e9f }, m.body.high = { -1e9f, -1e9f, -1e9f };
	for (const BodyPart &p : m.body.parts)
		for (size_t i = 0; i < p.corners.size(); i += 6) {
			const float at[3] = { p.corners[i], p.corners[i + 1] + p.y, p.corners[i + 2] + p.z };
			for (size_t k = 0; k < 3; k++)
				m.body.low[k] = std::min(m.body.low[k], at[k]), m.body.high[k] = std::max(m.body.high[k], at[k]);
		}
	return std::move(m.body);
}

} // namespace ngen
