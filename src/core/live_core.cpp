#include "live_core.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>
#include <string_view>

namespace live {

static constexpr float G = 1.35f, R = 287.0f, P0 = 101325.0f, T0 = 300.0f, PI = 3.14159265f;
static constexpr float CV = R / (G - 1.0f), CP = G * CV;
static constexpr int MOST_CELLS = 256;

float Engine::random() {
	luck ^= luck << 13;
	luck ^= luck >> 7;
	luck ^= luck << 17;
	return float(double(luck >> 11) * (1.0 / 9007199254740992.0));
}

float Engine::since_bang(const Cylinder &c) const {
	return two_stroke ? float(fmod(angle + 1440.0 - c.at, 360.0)) : float(fmod(angle + 1440.0 - c.at, 720.0));
}

float Engine::bell() {
	float sum = 0;
	for (int i = 0; i < 6; i++)
		sum += random();
	return (sum - 3.0f) * 1.41421f;
}

// Kilograms per second through a hole, from the higher pressure to the lower.
static float hole(float pa, float ta, float pb, float tb, float area) {
	float sign = 1;
	if (pb > pa) {
		std::swap(pa, pb);
		ta = tb;
		sign = -1;
	}
	float ratio = std::max(pb / pa, 0.5369f);
	float k = powf(ratio, 1.0f / G);
	float s = 2.0f * G / (G - 1.0f) * (1.0f - ratio / k);
	return sign * area * pa / sqrtf(R * ta) * k * sqrtf(s > 0 ? s : 0);
}

static inline void hllc(float rl, float ul, float pl, float rr, float ur, float pr, float *f0, float *f1, float *f2) {
	float cl = sqrtf(G * pl / rl), cr = sqrtf(G * pr / rr);
	float sl = fminf(ul - cl, ur - cr), sr = fmaxf(ul + cl, ur + cr);
	float el = pl / (G - 1) + 0.5f * rl * ul * ul, er = pr / (G - 1) + 0.5f * rr * ur * ur;
	float ml = rl * (sl - ul), mr = rr * (sr - ur);
	float sm = (pr - pl + ml * ul - mr * ur) / (ml - mr);
	bool left = sm >= 0;
	float r = left ? rl : rr, u = left ? ul : ur, p = left ? pl : pr, e = left ? el : er, s = left ? sl : sr;
	float a = r * u, b = r * u * u + p, c = u * (e + p);
	bool inside = left ? sl < 0 : sr > 0;
	float star = r * (s - u) / (s - sm);
	float es = star * (e / r + (sm - u) * (sm + p / (r * (s - u))));
	*f0 = inside ? a + s * (star - r) : a;
	*f1 = inside ? b + s * (star * sm - r * u) : b;
	*f2 = inside ? c + s * (es - e) : c;
}

static inline float limited(float a, float b) {
	float ab = a * b;
	return ab > 0 ? 2 * ab / (a + b) : 0;
}

void Engine::flow(Pipe &q) {
	alignas(32) float rr[MOST_CELLS], u[MOST_CELLS], p[MOST_CELLS];
	alignas(32) float a0[MOST_CELLS], a1[MOST_CELLS], a2[MOST_CELLS], b0[MOST_CELLS], b1[MOST_CELLS], b2[MOST_CELLS];
	const int n = q.n;
	const float h = dt / q.dx * 0.5f;
	for (int i = 0; i < n; i++) {
		rr[i] = q.r[i];
		u[i] = q.m[i] / rr[i];
		p[i] = (G - 1) * (q.e[i] - 0.5f * q.m[i] * u[i]);
	}
	auto cell = [&](int i, int l, int k) {
		float dr = limited(rr[i] - rr[l], rr[k] - rr[i]), du = limited(u[i] - u[l], u[k] - u[i]), dp = limited(p[i] - p[l], p[k] - p[i]);
		// Half a step ahead in time.
		float r1 = rr[i] - h * (u[i] * dr + rr[i] * du);
		float u1 = u[i] - h * (u[i] * du + dp / rr[i]);
		float p1 = p[i] - h * (u[i] * dp + G * p[i] * du);
		// A wave too steep for this would tear the gas apart.
		bool steep = r1 < fabsf(dr) || p1 < fabsf(dp);
		r1 = steep ? rr[i] : r1;
		u1 = steep ? u[i] : u1;
		p1 = steep ? p[i] : p1;
		dr = steep ? 0 : dr;
		du = steep ? 0 : du;
		dp = steep ? 0 : dp;
		a0[i] = r1 - 0.5f * dr;
		b0[i] = r1 + 0.5f * dr;
		a1[i] = u1 - 0.5f * du;
		b1[i] = u1 + 0.5f * du;
		a2[i] = p1 - 0.5f * dp;
		b2[i] = p1 + 0.5f * dp;
	};
	cell(0, 0, 1);
	for (int i = 1; i < n - 1; i++)
		cell(i, i - 1, i + 1);
	cell(n - 1, n - 2, n - 1);
	float *f0 = q.f0.data(), *f1 = q.f1.data(), *f2 = q.f2.data();
	for (int i = 1; i < n; i++)
		hllc(b0[i - 1], b1[i - 1], b2[i - 1], a0[i], a1[i], a2[i], &f0[i], &f1[i], &f2[i]);
}

// What the gas does in a pipe that widens or narrows. The loop in step() does the same for straight ones.
void Engine::move_horn(Pipe &q) {
	const float h = dt / q.dx, least = 0.05f * P0 / (G - 1);
	const float slowly = 1 - expf(-2 * PI * 60 * dt), wool = q.soak * dt / (1 + q.soak * dt);
	for (int k = 0; k < q.n; k++) {
		const float a = q.wide[size_t(k)], b = q.wide[size_t(k) + 1], middle = 0.5f * (a + b), rub = 2 * q.rub / sqrtf(4 * middle / PI) * dt;
		const float before = (G - 1) * (q.e[k] - 0.5f * q.m[k] * q.m[k] / q.r[k]);
		const float r = fmaxf(q.r[k] - h * (b * q.f0[k + 1] - a * q.f0[k]) / middle, 0.02f);
		// The slanted wall pushes on the gas along the pipe.
		const float m = q.m[k] - h * (b * q.f1[k + 1] - a * q.f1[k] - before * (b - a)) / middle;
		const float e = q.e[k] - h * (b * q.f2[k + 1] - a * q.f2[k]) / middle;
		float u = m / r, heat = fminf(fmaxf(e - 0.5f * m * u, least), r * CV * 3500);
		u = fminf(fmaxf(u, -1800.0f), 1800.0f);
		u /= 1 + rub * fabsf(u);
		q.slow[k] += slowly * (u - q.slow[k]);
		if (k >= q.wool_from)
			u -= (u - q.slow[k]) * wool;
		const float w = rub * (fabsf(u) + 8), temp = heat / (r * CV);
		heat = r * CV * (temp + (q.wall - temp) * w / (1 + w));
		q.r[k] = r;
		q.m[k] = r * u;
		q.e[k] = heat + 0.5f * r * u * u;
	}
}

static float valve(float at, float from, float to, float snap = 0) {
	float x = (at - from) / (to - from);
	if (x <= 0 || x >= 1)
		return 0;
	const float lift = powf(sinf(PI * x), 1.3f);
	// Once a real valve is a quarter of its width open, the port behind it lets no more through.
	return snap > 0 ? tanhf(lift * snap) / tanhf(snap) : lift;
}

// --- Sound -------------------------------------------------------------------------------------

void Bells::add(float rate, float tone, float fade, float loud) {
	if (tone > rate * 0.4f)
		return;
	float turn = 2 * PI * tone / rate, keep = expf(-1.0f / (fade * rate));
	a1.push_back(2 * keep * cosf(turn));
	a2.push_back(-keep * keep);
	gain.push_back(loud * keep * sinf(turn));
	y1.push_back(0);
	y2.push_back(0);
}

float Bells::ring(float hit) {
	const int n = int(gain.size());
	float sum = 0;
	float *__restrict one = y1.data(), *__restrict two = y2.data();
	const float *__restrict c1 = a1.data(), *__restrict c2 = a2.data(), *__restrict g = gain.data();
	for (int i = 0; i < n; i++) {
		float now = c1[i] * one[i] + c2[i] * two[i] + g[i] * hit;
		two[i] = one[i];
		one[i] = now;
		sum += now;
	}
	return sum;
}

float Ear::hear(float sound, float pass, float slow) {
	high = pass * (high + sound - last_in);
	last_in = sound;
	power += slow * (high * high - power);
	return sqrtf(power) + 1e-9f;
}

// Reads the words of one line. Not with the streams of C++: their number reading breaks when the
// graphics driver has brought its own copy of the C++ library, and that crashed the game.
struct Words {
	std::string_view left;
	Words &operator>>(std::string_view &word) {
		const size_t from = std::min(left.find_first_not_of(" \t\r"), left.size());
		left.remove_prefix(from);
		word = left.substr(0, left.find_first_of(" \t\r"));
		left.remove_prefix(word.size());
		return *this;
	}
	template <class Number>
	Words &operator>>(Number &number) {
		std::string_view word;
		*this >> word;
		std::from_chars(word.data(), word.data() + word.size(), number);
		return *this;
	}
	Words &operator>>(bool &yes) {
		std::string_view word;
		*this >> word;
		yes = word == "1";
		return *this;
	}
};

bool Engine::load(const std::string &recipe, float new_rate) {
	*this = Engine();
	rate = new_rate;
	dt = 1.0f / rate;
	// The fastest wave may cross about half a cell in one step.
	const float cell = 1000.0f * dt / 0.55f;
	auto end = [](std::string_view name, char &kind, int &to) {
		kind = name.empty() ? '?' : name[0];
		if (!name.empty())
			std::from_chars(name.data() + 1, name.data() + name.size(), to);
	};
	std::string_view lines(recipe);
	while (!lines.empty()) {
		const size_t length = std::min(lines.find('\n'), lines.size());
		Words s{ lines.substr(0, length) };
		lines.remove_prefix(std::min(length + 1, lines.size()));
		std::string_view word;
		s >> word;
		if (word == "engine")
			s >> bore >> stroke >> rod >> ratio >> diesel;
		else if (word == "valves")
			s >> ivo >> ivc >> evo >> evc >> intake >> exhaust;
		else if (word == "turns")
			s >> turns;
		else if (word == "strokes") {
			int strokes = 4;
			s >> strokes;
			two_stroke = strokes == 2;
		} else if (word == "snap")
			s >> snap;
		else if (word == "coast")
			s >> coast;
		else if (word == "luck")
			s >> rough >> rough_off >> missed_off;
		else if (word == "hiss")
			s >> rush >> hiss;
		else if (word == "sound")
			s >> metal >> walls >> clicks >> rasp >> top >> trim;
		else if (word == "revs")
			s >> idle >> redline >> boost_from >> boost_full;
		else if (word == "pops")
			s >> pops >> pop_at;
		else if (word == "cyl") {
			Cylinder c;
			s >> c.at >> c.strength;
			cylinders.push_back(c);
		} else if (word == "case") {
			// The room under a piston: its litres with the piston down, kelvin, walls, and whose it is.
			Volume v;
			s >> v.litres >> v.wall >> v.walls >> v.under;
			v.litres *= 1e-3f;
			v.dead = v.litres;
			v.energy = P0 * v.litres / (G - 1);
			v.mass = P0 * v.litres / (R * v.wall);
			volumes.push_back(v);
		} else if (word == "vol" || word == "air") {
			Volume v;
			float size = 0, kelvin = 300;
			s >> size >> kelvin;
			if (word == "vol") {
				s >> v.walls;
				v.litres = size * 1e-3f;
			} else {
				v.litres = 1;
				v.fixed = true;
				v.push = size - 1e5f;
			}
			v.wall = kelvin;
			v.energy = P0 * v.litres / (G - 1);
			v.mass = P0 * v.litres / (R * kelvin);
			volumes.push_back(v);
		} else if (word == "pipe") {
			Pipe q;
			float metres = 0, area = 0;
			std::string_view a, b;
			s >> metres >> area >> q.wall >> q.rub >> q.soak >> a >> b;
			q.n = std::clamp(int(lroundf(metres / cell)), 2, MOST_CELLS);
			q.dx = metres / q.n;
			// A wave of hot gas may not jump over a whole cell in one step. At the low rate of a slow phone,
			// the shortest pipes are too short for that, and get a little longer. Better rates stay as they are.
			if (rate < 31000)
				q.dx = std::max(q.dx, 1600 * dt);
			q.area = area * 1e-4f;
			end(a, q.kind[0], q.to[0]);
			end(b, q.kind[1], q.to[1]);
			q.r.assign(q.n, P0 / (R * q.wall));
			q.m.assign(q.n, 0);
			q.e.assign(q.n, P0 / (G - 1));
			q.slow.assign(q.n, 0);
			q.f0.assign(q.n + 1, 0);
			q.f1 = q.f2 = q.f0;
			pipes.push_back(q);
		} else if (word == "horn") {
			// A pipe that is not the same all the way: metres, kelvin, rub, soak and the share of its length where the
			// wool starts, its ends, and then points with that share and the square centimetres there.
			Pipe q;
			float metres = 0, wool_from = 0;
			std::string_view a, b;
			s >> metres >> q.wall >> q.rub >> q.soak >> wool_from >> a >> b;
			std::vector<std::pair<float, float>> points;
			while (s.left.find_first_not_of(" \t\r") != std::string_view::npos) {
				std::pair<float, float> point{ 0, 0 };
				s >> point.first >> point.second;
				if (!(point.second > 0) || (!points.empty() && point.first < points.back().first))
					return false;
				points.push_back(point);
			}
			if (points.size() < 2 || !(metres > 0))
				return false;
			q.n = std::clamp(int(lroundf(metres / cell)), 2, MOST_CELLS);
			q.dx = std::max(metres / q.n, rate < 31000 ? 1600 * dt : 0.0f);
			q.wool_from = int(wool_from * q.n);
			for (int k = 0; k <= q.n; k++) {
				const float at = float(k) / q.n;
				size_t i = 1;
				while (i + 1 < points.size() && points[i].first < at)
					i++;
				// It goes evenly in width and not in area, like a cone.
				const auto &[from, small] = points[i - 1];
				const auto &[to, big] = points[i];
				const float share = std::clamp((at - from) / std::max(to - from, 1e-6f), 0.0f, 1.0f), across = sqrtf(small) + (sqrtf(big) - sqrtf(small)) * share;
				q.wide.push_back(across * across * 1e-4f);
			}
			q.area = q.wide[0];
			end(a, q.kind[0], q.to[0]);
			end(b, q.kind[1], q.to[1]);
			q.r.assign(q.n, P0 / (R * q.wall));
			q.m.assign(q.n, 0);
			q.e.assign(q.n, P0 / (G - 1));
			q.slow.assign(q.n, 0);
			q.f0.assign(q.n + 1, 0);
			q.f1 = q.f2 = q.f0;
			pipes.push_back(q);
		} else if (word == "ports") {
			// The ports of a cylinder open straight into a room.
			int whose = -1, room = -1;
			s >> whose >> room;
			if (size_t(whose) >= cylinders.size() || size_t(room) >= volumes.size())
				return false;
			cylinders[size_t(whose)].from = room;
		} else if (word == "gap") {
			Gap g;
			s >> g.a >> g.b >> g.closed >> g.open;
			g.closed *= 1e-4f;
			g.open *= 1e-4f;
			gaps.push_back(g);
		} else if (word == "reed") {
			// Leaves of steel that let air into the second room and not back out.
			Gap g;
			s >> g.a >> g.b >> g.open;
			g.open *= 1e-4f;
			g.reed = true;
			gaps.push_back(g);
		} else if (word == "out") {
			Mouth o;
			s >> o.gain;
			mouths.push_back(o);
		}
	}
	if (cylinders.empty() || volumes.empty() || mouths.empty() || !(turns > 0))
		return false;
	idle *= turns, redline *= turns, boost_from *= turns, boost_full *= turns;
	for (const Pipe &q : pipes)
		for (int side = 0; side < 2; side++) {
			const size_t most = q.kind[side] == 'v' ? volumes.size() : q.kind[side] == 'o' ? mouths.size() : cylinders.size();
			if (size_t(q.to[side]) >= most)
				return false;
			if (q.kind[side] == 'o')
				mouths[q.to[side]].area = q.wide.empty() ? q.area : q.wide[side ? q.n : 0];
		}
	for (const Gap &g : gaps)
		if (size_t(g.a) >= volumes.size() || size_t(g.b) >= volumes.size())
			return false;
	if (pop_at >= int(volumes.size()))
		return false;
	for (const Volume &v : volumes)
		if (v.under >= int(cylinders.size()) || (v.under >= 0 && !(v.dead > 0)))
			return false;
	// Hot gas can go more than 1100 metres in a second. A room that it empties in one step makes the sums blow up,
	// which happened to the smallest ones at the low rate of a slow phone. Better rates stay as they are.
	for (const Pipe &q : pipes)
		for (int side = 0; side < 2 && rate < 31000; side++)
			if (q.kind[side] == 'v' && !volumes[q.to[side]].fixed) {
				Volume &v = volumes[q.to[side]];
				const float least = 1600 * q.area * dt;
				if (v.litres < least) {
					const float more = least / v.litres;
					v.litres = least;
					v.mass *= more;
					v.energy *= more;
				}
			}

	piston = PI / 4 * bore * bore;
	swept = piston * stroke;
	clear = swept / (ratio - 1);
	crank = stroke / 2;
	conrod = stroke * rod;
	if (rate < 31000) {
		// Nor may a valve empty the little room above a piston in one step. Only the V10 has such big ones.
		const float most = clear / (400 * dt) * 1e4f;
		intake = std::min(intake, most);
		exhaust = std::min(exhaust, most);
	}
	// Crank, flywheel and clutch. Light ones let the bangs shake the speed more.
	inertia = 0.13f * swept * cylinders.size() * 1000.0f;
	for (Cylinder &c : cylinders) {
		c.mass = P0 * (clear + swept / 2) / (R * 400);
		c.energy = c.mass * CV * 400;
		c.p = P0;
	}
	omega = idle * 6.0f;

	// The metal: many close notes that die out quickly. Every cylinder sits in another place.
	auto bells = [&](Bells &to, int notes, float low, float high, float lasts, float dark, float share) {
		std::vector<float> loud(notes);
		float all = 0;
		for (float &l : loud) {
			l = bell();
			all += l * l;
		}
		for (float l : loud) {
			float tone = low * powf(high / low, random());
			to.add(rate, tone, lasts * (0.4f + 0.9f * random()) * powf(low / tone, 0.4f), share * l / sqrtf(all) * powf(low / tone, dark));
		}
	};
	bells(block, 48, 350, 5000, 0.007f, 0.75f, 1);
	own.resize(cylinders.size());
	for (Bells &b : own)
		bells(b, 16, 450, 5000, 0.005f, 0.7f, 1);
	bells(pipe_steel, 32, 260, 2600, 0.012f, 0.9f, 1);
	bells(valves, 48, 650, 3800, 0.004f, 0.85f, 1);
	delay.assign(size_t(rate * 0.012f) + 8, 0);
	return true;
}

// Moves the gas on by one sample.
void Engine::step(const Controls &wanted, float &air, float &knock_shared) {
	const bool cranking = wanted.cranking && !wanted.running;
	const float rpm = cranking ? 245.0f : std::max(wanted.rpm, 0.0f);
	const float share = std::clamp((rpm - idle) / (redline - idle), 0.0f, 1.0f);
	omega += (rpm * 6.0f - omega) * (1 - expf(-dt / 0.012f));
	gas += (std::clamp(wanted.running ? wanted.gas : cranking ? 0.25f : 0.0f, 0.0f, 1.0f) - gas) * (dt / 0.018f);
	const float push = std::clamp((omega / 6.0f - boost_from) / (boost_full - boost_from), 0.0f, 1.0f) * gas;
	spool += (push - spool) * (dt / (push > spool ? 0.28f : 0.10f));
	const float turning = omega * (1 + swing);
	angle += double(turning) * dt;
	if (angle > 720.0 * 1e6)
		angle -= 720.0 * 1e6;
	// As loud as in engine_sim.c, which takes 128000 steps a second.
	rush_now += (1 - expf(-dt * 2 * PI * 5000)) * (bell() * sqrtf(rate / 128000.0f) - rush_now);

	for (Volume &v : volumes) {
		v.dm = v.de = 0;
		if (v.fixed) {
			// Only behind the turbo is there more than the air outside.
			const float p = 1e5f + (wanted.has_sim && v.push > 0 ? wanted.boost_bar * 1e5f : v.push * spool);
			v.energy = p * v.litres / (G - 1);
			v.mass = p * v.litres / (R * v.wall);
		}
	}
	for (Volume &v : volumes) {
		if (v.under < 0)
			continue;
		// The piston goes up and the room under it grows. The gas in there works on it too, but so little that
		// the torque leaves it out.
		const float a = since_bang(cylinders[size_t(v.under)]) * PI / 180, sa = sinf(a);
		const float down = crank + conrod - crank * cosf(a) - sqrtf(conrod * conrod - crank * crank * sa * sa);
		const float now = v.dead + piston * (stroke - down);
		v.energy *= powf(v.litres / now, G - 1);
		v.litres = now;
	}
	for (Cylinder &c : cylinders)
		c.dm = c.de = c.df = 0;

	for (Pipe &q : pipes) {
		flow(q);
		for (int side = 0; side < 2; side++) {
			const int k = side ? q.n - 1 : 0, face = side ? q.n : 0;
			const float away = side ? 1.0f : -1.0f;
			const float r = q.r[k], u = q.m[k] / r * away, p = (G - 1) * (q.e[k] - 0.5f * r * u * u), c = sqrtf(G * p / r);
			const float wide = q.wide.empty() ? q.area : q.wide[size_t(face)];
			float f0, f1, f2; // Counted towards the end of the pipe.
			if (q.kind[side] == 'v') {
				Volume &v = volumes[q.to[side]];
				const float vp = (G - 1) * v.energy / v.litres;
				hllc(r, u, p, v.mass / v.litres, 0, vp, &f0, &f1, &f2);
				v.dm += f0 * wide;
				v.de += f2 * wide;
			} else if (q.kind[side] == 'o') {
				// The air outside is pushed along, so high notes leave and low ones bounce back.
				Mouth &o = mouths[q.to[side]];
				const float tau = 0.61f * sqrtf(wide / PI) / c;
				o.press += dt / (tau + dt) * (u - o.press);
				const float pg = std::max(P0 + r * c * (u - o.press), 0.3f * P0);
				if (u < c) {
					const float rg = u > 0 ? r * powf(pg / p, 1 / G) : P0 / (R * T0);
					hllc(r, u, p, rg, u + (p - pg) / (r * c), pg, &f0, &f1, &f2);
				} else {
					f0 = r * u;
					f1 = r * u * u + p;
					f2 = u * (q.e[k] + p);
				}
				o.q = f0 * wide;
				o.u = u;
				o.density = r;
			} else {
				Cylinder &y = cylinders[q.to[side]];
				const float turned = since_bang(y);
				const bool in = q.kind[side] == 'i';
				const float area = (in ? valve(turned, ivo, ivc, snap) * intake : valve(turned, evo, evc, snap) * exhaust) * 1e-4f;
				float md = 0, heat = 0;
				if (area > 0) {
					const float ct = y.energy / (y.mass * CV), pt = p / (r * R);
					md = hole(y.p, ct, p, pt, area) * (1 + rush * rush_now); // The rush past the valve is rough.
					heat = CP * (md > 0 ? ct : pt);
					y.dm -= md;
					y.de -= md * heat;
					if (in)
						y.df -= md;
					else if (md > 0)
						y.df -= md * y.fresh / y.mass;
				}
				const float ub = std::max(-md / wide / r, -0.95f * c);
				f0 = -md / wide;
				f1 = std::max(p + r * c * (u - ub), 0.2f * p) + r * ub * ub;
				f2 = f0 * heat;
			}
			q.f0[face] = f0 * away;
			q.f1[face] = f1;
			q.f2[face] = f2 * away;
		}
		if (!q.wide.empty()) {
			move_horn(q);
			continue;
		}
		const float h = dt / q.dx, wide = sqrtf(4 * q.area / PI);
		const float least = 0.05f * P0 / (G - 1), rub = 2 * q.rub / wide * dt, warm = 2 * q.rub / wide * dt;
		const float slowly = 1 - expf(-2 * PI * 60 * dt), wool = q.soak * dt / (1 + q.soak * dt);
		float *__restrict qr = q.r.data(), *__restrict qm = q.m.data(), *__restrict qe = q.e.data(), *__restrict qs = q.slow.data();
		const float *__restrict f0 = q.f0.data(), *__restrict f1 = q.f1.data(), *__restrict f2 = q.f2.data();
		for (int k = 0; k < q.n; k++) {
			const float r = fmaxf(qr[k] - h * (f0[k + 1] - f0[k]), 0.02f);
			const float m = qm[k] - h * (f1[k + 1] - f1[k]);
			const float e = qe[k] - h * (f2[k + 1] - f2[k]);
			float u = m / r;
			float heat = fminf(fmaxf(e - 0.5f * m * u, least), r * CV * 3500);
			u = fminf(fmaxf(u, -1800.0f), 1800.0f);
			u /= 1 + rub * fabsf(u);
			// The wool in a silencer soaks up the pulses and lets the steady flow through.
			qs[k] += slowly * (u - qs[k]);
			u -= (u - qs[k]) * wool;
			// Warmth lost to the wall, by the same rubbing.
			const float w = warm * (fabsf(u) + 8), temp = heat / (r * CV);
			heat = r * CV * (temp + (q.wall - temp) * w / (1 + w));
			qr[k] = r;
			qm[k] = r * u;
			qe[k] = heat + 0.5f * r * u * u;
		}
	}

	for (Cylinder &y : cylinders) {
		if (y.from < 0)
			continue;
		Volume &v = volumes[size_t(y.from)];
		const float area = valve(since_bang(y), ivo, ivc, snap) * intake * 1e-4f;
		y.came = 0;
		if (area > 0) {
			const float ct = y.energy / (y.mass * CV), vt = v.energy / (v.mass * CV);
			y.came = hole((G - 1) * v.energy / v.litres, vt, y.p, ct, area) * (1 + rush * rush_now);
			const float heat = CP * (y.came > 0 ? vt : ct);
			y.dm += y.came;
			y.de += y.came * heat;
			y.df += y.came > 0 ? y.came : y.came * y.fresh / y.mass;
			v.dm -= y.came;
			v.de -= y.came * heat;
		}
	}
	for (const Gap &g : gaps) {
		Volume &a = volumes[g.a], &b = volumes[g.b];
		const float ta = a.energy / (a.mass * CV), tb = b.energy / (b.mass * CV);
		// A throttle opens much more in the first bit of the pedal than in the last.
		float area = g.closed == g.open ? g.open : g.closed * powf(g.open / g.closed, gas);
		if (g.reed) // Bent open by 5 kilopascal.
			area = g.open * std::clamp(((G - 1) * a.energy / a.litres - (G - 1) * b.energy / b.litres) / 5000, 0.0f, 1.0f);
		const float md = hole((G - 1) * a.energy / a.litres, ta, (G - 1) * b.energy / b.litres, tb, area);
		const float heat = CP * (md > 0 ? ta : tb);
		a.dm -= md;
		a.de -= md * heat;
		b.dm += md;
		b.de += md * heat;
	}
	if (bang_left > 0) {
		// It swells and dies down, so it doesn't click. The same energy as a steady push.
		volumes[pop_at].de += bang * sinf(PI * (1 - bang_left / bang_lasts)) * PI / 2;
		bang_left -= dt;
	}
	for (Volume &v : volumes) {
		if (v.fixed)
			continue;
		v.mass = std::max(v.mass + v.dm * dt, 0.05f * P0 * v.litres / (R * 1500));
		v.energy = std::max(v.energy + v.de * dt, 0.05f * P0 * v.litres / (G - 1));
		v.energy += v.mass * CV * (v.wall - v.energy / (v.mass * CV)) * v.walls * dt;
	}

	// A cold or broken engine runs rough and misses some bangs.
	const float worse = std::max(0.6f - wanted.warmth, 0.0f) * 0.14f + (1 - wanted.condition) * 0.18f;
	const float spread = rough_off + (rough - rough_off) * gas + worse;
	const float missed = std::min(missed_off * (1 - gas) + wanted.misfire, 0.85f);
	const bool antilag = wanted.antilag && wanted.running;
	const float begins = (diesel ? -4 : -20 + gas * (8 - omega / 6.0f / 700.0f)) + (antilag ? 28 : 0), lasts = diesel ? 75 - 30 * gas : 75 - 15 * gas;
	const float strong = (diesel ? 0.5e6f + 1.2e6f * gas : 2.55e6f) * (0.7f + 0.3f * wanted.condition);
	const float mean_speed = 2 * stroke * omega / 360.0f;
	float torque = 0;
	knock_shared = 0;
	for (Cylinder &y : cylinders) {
		double turned = angle + 720.0 - y.at + 360.0;
		int64_t cycle = int64_t(floor(turned / 720.0));
		float deg = float(turned - double(cycle) * 720.0) - 360.0f; // 0 is the top before the bang.
		if (two_stroke) {
			turned = angle + 360.0 - y.at + 180.0;
			cycle = int64_t(floor(turned / 360.0));
			deg = float(turned - double(cycle) * 360.0) - 180.0f;
		}
		if (cycle != y.cycle) {
			y.cycle = cycle;
			y.lit = false;
			y.burnt = 0;
		}
		const float a = deg * PI / 180, sa = sinf(a), ca = cosf(a), root = sqrtf(conrod * conrod - crank * crank * sa * sa);
		const float vol = clear + piston * (crank + conrod - crank * ca - root);
		const float lever = piston * (crank * sa + crank * crank * sa * ca / root);
		const float dv = lever * turning * PI / 180;
		if (!y.lit && deg > begins - 12 && deg < 90) {
			y.lit = true;
			float good = std::max(1 + spread * bell(), 0.0f);
			const bool fires = wanted.spark && wanted.running;
			if (!fires || random() < missed) {
				// What doesn't burn here collects in the hot exhaust, and may burn there.
				good = fires ? 0.12f * random() : 0.0f;
				if (wanted.running)
					fuel += y.fresh * 2.55e6f;
			}
			// With the pedal up at high revs only part of the fuel still comes.
			y.heat = y.fresh * strong * y.strength * good;
			if (antilag || (gas < 0.2f && share > 0.3f))
				fuel += (antilag ? 0.45f : 0.25f) * y.fresh * 2.55e6f;
			y.start = begins + 25 * spread * bell();
			y.length = lasts * std::max(1 + 0.6f * spread * bell(), 0.6f);
			if (pop_at >= 0 && (pops > 0 || antilag) && bang_left <= 0 && fuel > 60 && random() < (antilag ? 0.22f : pops * 0.09f * glow)) {
				const float burns = std::min(fuel, 900.0f) * (0.05f + 0.3f * random() * random());
				const float takes = 0.0012f + 0.0015f * random();
				bang = burns / takes;
				bang_left = bang_lasts = takes;
				fuel *= 0.3f;
				bangs++;
			}
		}
		if (y.lit && deg > y.start && y.burnt < 0.999f && deg < 120) {
			const float x = (deg - y.start) / y.length, b = 1 - expf(-5 * x * x * x);
			y.energy += y.heat * (b - y.burnt);
			y.burnt = b;
			if (b > 0.98f)
				y.fresh = 0;
		}
		const float temp = y.energy / (y.mass * CV);
		float loss = 3.26f * powf(bore, -0.2f) * powf(y.p / 1000, 0.8f) * powf(temp, -0.55f) * powf(2.28f * mean_speed + 2, 0.8f);
		loss *= (2 * piston + PI * bore * (vol / piston)) * (temp - 460);
		y.energy += (y.de - y.p * dv - loss) * dt;
		y.mass += y.dm * dt;
		y.fresh += y.df * dt;
		y.mass = std::max(y.mass, 0.05f * P0 * vol / (R * 1500));
		y.fresh = std::clamp(y.fresh, 0.0f, y.mass);
		y.energy = std::max(y.energy, 0.05f * P0 * vol / (G - 1));
		const float p = (G - 1) * y.energy / vol;
		y.knock = (p - y.p) * rate * piston;
		knock_shared += y.knock;
		y.p = p;
		torque += (p - P0) * lever;
		// A valve that lands on its seat ticks.
		const float before = deg - turning * dt;
		for (float closes : { ivc - 720.0f, evc - 720.0f, ivc, evc })
			if (before < closes && deg >= closes && !two_stroke)
				click += y.strength * (0.5f + 0.9f * random());
		if (two_stroke && before < evc - 360 && deg >= evc - 360) // Only those of the exhaust, if it has any.
			click += y.strength * (0.5f + 0.9f * random());
	}
	fuel *= 1 - dt * 3.0f;
	// The exhaust is only hot enough for bangs just after hard work.
	const float work = antilag ? 1.0f : gas * std::clamp(share * 1.6f - 0.3f, 0.0f, 1.0f);
	glow += (work - glow) * dt / (work > glow ? 0.25f : 0.55f);
	// Every bang speeds the crank up a little, and squeezing the next one slows it down.
	torque_mean += (torque - torque_mean) * dt * 12;
	swing += ((torque - torque_mean) / inertia / std::max(omega * PI / 180, 30.0f) - swing * 25) * dt;
	swing = std::clamp(swing, -0.08f, 0.08f);
	swinging = swing;

	air = 0;
	for (Mouth &o : mouths) {
		const float dq = (o.q - o.last) * rate;
		o.last = o.q;
		float sound = dq / (4 * PI); // Pascal at one metre.
		// The torn air behind the pipe hisses, most while a pulse comes out.
		const float w = sqrtf(4 * o.area / PI), speed = fabsf(o.u), f = 0.35f * speed / w + 60;
		o.near += std::min(2 * PI * f * dt, 0.9f) * (bell() * sqrtf(rate / (f + 100)) * 0.5f - o.near);
		o.far += std::min(2 * PI * f * 0.25f * dt, 0.9f) * (o.near - o.far);
		sound += (o.near - o.far) * 0.0035f * hiss * o.density * speed * speed * (speed / 340) * w;
		air += sound * o.gain;
	}
	if (cranking) {
		// The little gear of the starter whines, softer than the engine itself.
		starter = fmodf(starter + dt * (520 + swing * 1200), 1.0f);
		air += sinf(2 * PI * starter) * top * 0.15f;
	}
}

float Engine::sample(const Controls &wanted) {
	float air = 0, shared = 0;
	step(wanted, air, shared);
	const float pass = 1 / (1 + 2 * PI * 350 * dt), slow = dt / 0.16f;

	// The loud half of a wave travels faster than the quiet half, so its front gets steep.
	rasp_power += (air * air - rasp_power) * slow;
	delay[delay_at] = air;
	const float most = 0.06f * 720.0f / std::max(omega, 600.0f) / cylinders.size();
	const float wave = std::clamp(air / (sqrtf(rasp_power) + 1e-6f), -3.0f, 3.0f);
	const float ahead = 3.0f * std::min(rasp * 0.0005f, most) * rate;
	auto echo = [&](float late) {
		const float at = float(delay_at) - late + float(delay.size());
		const int first = int(at);
		const float part = at - first;
		return delay[first % delay.size()] * (1 - part) + delay[(first + 1) % delay.size()] * part;
	};
	// It never moves so fast that it reads the wave backwards or skips a part, which would sound like fizz.
	steep_at = std::clamp(1.0f + ahead - gas * wave * ahead / 3.0f, steep_at - 0.5f, steep_at + 0.5f);
	const float steep = echo(steep_at);

	float hit = block.ring(shared);
	for (size_t i = 0; i < own.size(); i++)
		hit += own[i].ring(cylinders[i].knock);
	const float steel = pipe_steel.ring(steep), tick = valves.ring(click);
	click = 0;
	const float share = std::clamp((omega / 6.0f - idle) / (redline - idle), 0.0f, 1.0f);
	const float loud = ear_air.hear(steep, pass, slow), busy = 1 - 0.45f * share;
	const float in_front = 1 + wanted.seat * 0.7f;
	// In the seat the exhaust is behind you, and behind a wall.
	seat_low += (1 - expf(-2 * PI * 420 * dt)) * (steep - seat_low);
	float sound = steep + wanted.seat * 0.75f * (seat_low - steep);
	sound += hit * std::min(loud / ear_block.hear(hit, pass, slow), 10.0f) * metal * busy * in_front;
	sound += steel * std::min(loud / ear_steel.hear(steel, pass, slow), 10.0f) * walls;
	sound += tick * std::min(loud / ear_valves.hear(tick, pass, slow), 10.0f) * clicks * busy * in_front;

	// The ground and the car around the pipe throw some of it back.
	const float waits[3] = { 0.0011f, 0.0043f, 0.0097f }, louds[3] = { 0.30f, 0.16f, 0.12f }, dulls[3] = { 2600, 1600, 1100 };
	for (int i = 0; i < 3; i++) {
		dull[i] += (1 - expf(-2 * PI * dulls[i] * dt)) * (echo(1.0f + ahead + waits[i] * rate) - dull[i]);
		sound += louds[i] * dull[i];
	}
	delay_at = (delay_at + 1) % delay.size();
	// Ears pick out the notes above 700.
	band_low += (1 - expf(-2 * PI * 900 * dt)) * (sound - band_low);
	band_high += (1 - expf(-2 * PI * 6500 * dt)) * (sound - band_low - band_high);
	sound += 0.3f * band_high;
	// The rumble that the bigger cells of the live pipes leave out.
	rumble += (1 - expf(-2 * PI * 180 * dt)) * (sound - rumble);
	sound += 0.7f * rumble;
	const float keep = 1 / (1 + 2 * PI * 38 * dt);
	low_out = keep * (low_out + sound - low_in);
	low_in = sound;
	low_out2 = keep * (low_out2 + low_out - low_in2);
	low_in2 = low_out;

	// Idling has to be heard, and full gas must not drown everything.
	const float now = ear_all.hear(low_out2, pass, slow);
	loudest = now;
	const float even = 0.17f * trim / top * powf(top / std::max(now, top * 0.002f), 0.42f);
	fade_in = std::min(fade_in + dt / 0.15f, 1.0f);
	return tanhf(low_out2 * even * 1.05f) / 1.05f * fade_in;
}

void Engine::play(const Controls &asked, float *out, int count) {
	Controls wanted = asked;
	wanted.rpm *= turns;
	for (int i = 0; i < count; i++) {
		out[i] = broken ? 0.0f : sample(wanted);
		if (!std::isfinite(out[i])) {
			broken = true;
			out[i] = 0;
		}
	}
}

// Every number that sample() makes stays out of this, so that one always sounds the same.
void Engine::listen(const Controls &asked, Sources &to) {
	Controls wanted = asked;
	wanted.rpm *= turns;
	if (breathes_in.size() != mouths.size()) {
		// The air of an intake is cold, that of an exhaust is not.
		breathes_in.assign(mouths.size(), 0);
		for (const Pipe &q : pipes)
			for (int side = 0; side < 2; side++)
				if (q.kind[side] == 'o')
					breathes_in[size_t(q.to[side])] = q.wall < 400;
	}
	float air = 0, before = 0, before_in = 0;
	auto flowing = [&](float &out, float &in) {
		for (size_t i = 0; i < mouths.size(); i++)
			(breathes_in[i] ? in : out) += mouths[i].q * mouths[i].gain;
	};
	flowing(before, before_in);
	to = Sources();
	// With the pedal up above idle a real engine gets hardly any fuel: it is pushed around and breathes
	// evenly. Only near idle it has to burn by itself again, with all its luck. This lends step() other
	// numbers instead of changing it, because then Gunkride's sound would round differently.
	const float share = std::clamp((wanted.rpm - idle) / (redline - idle), 0.0f, 1.0f);
	const float cut = coast > 0 ? std::clamp((share - 0.04f) / 0.12f, 0.0f, 1.0f) * std::clamp(1 - gas / 0.08f, 0.0f, 1.0f) : 0.0f;
	shut += (cut - shut) * std::min(dt / 0.12f, 1.0f);
	const float lent_rough = rough_off, lent_missed = missed_off, fed = 1 - coast * shut;
	rough_off += (std::min(rough_off, rough) - rough_off) * shut;
	missed_off *= 1 - shut;
	for (Cylinder &c : cylinders)
		c.strength *= fed;
	step(wanted, air, to.shared);
	rough_off = lent_rough;
	missed_off = lent_missed;
	for (Cylinder &c : cylinders)
		c.strength /= fed;
	float now = 0, now_in = 0, area = 0;
	flowing(now, now_in);
	to.exhaust = (now - before) * rate / (4 * PI);
	to.intake = (now_in - before_in) * rate / (4 * PI);
	for (size_t i = 0; i < mouths.size(); i++)
		if (!breathes_in[i]) {
			to.speed += fabsf(mouths[i].u) * mouths[i].area;
			area += mouths[i].area;
		}
	to.speed /= std::max(area, 1e-9f);
	to.click = click;
	click = 0;
	to.starter = wanted.cranking && !wanted.running ? 1 + swing : 0;
	to.omega = omega / turns;
	to.gas = gas;
	if (!std::isfinite(to.exhaust) || !std::isfinite(to.intake) || !std::isfinite(to.shared)) {
		broken = true;
		to = Sources();
	}
}

// --- Telemetry ---------------------------------------------------------------------------------

void TelemetrySnapshot::reserve() {
	cylinders.reserve(16);
	pipes.reserve(128);
	pressure_pa.reserve(32768);
	velocity_mps.reserve(32768);
}

void Engine::snapshot(TelemetrySnapshot &to) const {
	to.crank_deg = float(fmod(angle, 720.0));
	to.omega_deg_s = omega / turns;
	to.gas = gas;
	to.torque_nm = torque_mean * turns;
	to.loudness = loudest;
	to.bangs = bangs;
	to.broken = broken;
	to.cylinders.resize(cylinders.size());
	for (size_t i = 0; i < cylinders.size(); i++) {
		const Cylinder &y = cylinders[i];
		CylinderState &c = to.cylinders[i];
		c.crank_deg = since_bang(y);
		const float a = c.crank_deg * PI / 180, sa = sinf(a);
		const float down = crank + conrod - crank * cosf(a) - sqrtf(conrod * conrod - crank * crank * sa * sa);
		c.piston = 1 - down / stroke;
		c.volume_m3 = clear + piston * down;
		c.intake_lift = valve(c.crank_deg, ivo, ivc);
		c.exhaust_lift = valve(c.crank_deg, evo, evc);
		c.pressure_pa = y.p;
		c.temp_k = y.energy / (y.mass * CV);
		c.burnt = y.burnt;
	}
	size_t cells = 0;
	for (const Pipe &q : pipes)
		cells += q.n;
	to.pipes.resize(pipes.size());
	to.pressure_pa.resize(cells);
	to.velocity_mps.resize(cells);
	size_t at = 0;
	for (size_t i = 0; i < pipes.size(); i++) {
		const Pipe &q = pipes[i];
		PipeState &s = to.pipes[i];
		s.first_cell = uint32_t(at);
		s.cells = uint32_t(q.n);
		s.length_m = q.dx * q.n;
		s.area_m2 = q.area;
		for (int side = 0; side < 2; side++) {
			s.kind[side] = q.kind[side];
			s.to[side] = q.to[side];
		}
		for (int k = 0; k < q.n; k++, at++) {
			const float u = q.m[k] / q.r[k];
			to.velocity_mps[at] = u;
			to.pressure_pa[at] = (G - 1) * (q.e[k] - 0.5f * q.m[k] * u);
		}
	}
}

Probe Engine::probe() const {
	Probe out;
	out.angle_deg = angle;
	for (const Cylinder &y : cylinders) {
		const float a = since_bang(y) * PI / 180, sa = sinf(a), ca = cosf(a);
		const float root = sqrtf(conrod * conrod - crank * crank * sa * sa);
		out.torque_nm += (y.p - P0) * piston * (crank * sa + crank * crank * sa * ca / root);
		out.peak_pa = std::max(out.peak_pa, y.p);
		out.intake_kg_s += y.came;
	}
	out.torque_nm *= turns; // The same work over more turns of the shaft.
	// What went through the valves in the last step still stands in the ends of the pipes.
	for (const Pipe &q : pipes)
		for (int side = 0; side < 2; side++) {
			if (q.kind[side] != 'i' && q.kind[side] != 'e')
				continue;
			const float into = q.f0[side ? q.n : 0] * (side ? 1.0f : -1.0f) * (q.wide.empty() ? q.area : q.wide[size_t(side ? q.n : 0)]);
			if (q.kind[side] == 'i')
				out.intake_kg_s += into;
			else
				out.exhaust_kg_s -= into;
		}
	return out;
}

} // namespace live
