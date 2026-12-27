// Moves the gas of the whole engine on by one sample: valves, cylinders, rooms and open ends. The gas inside the
// pipes is in pipe_gas.inl. What of it is heard is in live_core.cpp.
//
// Mind the order of the sums, as in pipe_gas.inl: this is built without -ffast-math, so the compiler keeps it.
// It is the order that the compiler had chosen while this still was a part of live_core.cpp with -ffast-math. A
// tidier one is as good for the engine, but every engine would sound a tiny bit different from Gunkride.
#include "live_core.h"

#include <algorithm>
#include <cmath>

namespace live {

static constexpr float G = 1.35f, R = 287.0f, P0 = 101325.0f, T0 = 300.0f, PI = 3.14159265f;
static constexpr float CV = R / (G - 1.0f), CP = G * CV, RADIAN = PI * (1 / 180.0f);

float Engine::random() {
	luck ^= luck << 13;
	luck ^= luck >> 7;
	luck ^= luck << 17;
	return float(double(int64_t(luck >> 11)) * (1.0 / 9007199254740992.0));
}

// Six numbers of luck around 0.
float Engine::six() {
	const float a = random(), b = random(), c = random(), d = random(), e = random(), f = random();
	return ((a - 3.0f) + (b + c)) + ((d + e) + f);
}

float Engine::bell() { return six() * 1.41421f; }

// Kilograms per second through a hole, from the higher pressure to the lower.
static float hole(float pa, float ta, float pb, float tb, float area) {
	float push = pa * area;
	if (pb > pa) {
		std::swap(pa, pb);
		ta = tb;
		push = -pa * area;
	}
	const float ratio = pb / pa, fast = push / sqrtf(ta * R);
	// At the speed of sound it can't get any faster. These are the numbers from below for a ratio of 0.5369.
	if (ratio < 0.5369f)
		return fast * 0.630842626094818115234375f * 1.07181227207183837890625f;
	const float k = powf(ratio, 1.0f / G), s = (1.0f - ratio / k) * (2.0f * G / (G - 1.0f));
	return s > 0 ? k * fast * sqrtf(s) : 0;
}

// What goes through a wall between two gases. As in pipe_gas.inl, but for one wall, with the pipe
// on the left.
static inline void hllc(float rl, float ul, float pl, float rr, float ur, float pr, float &f0, float &f1, float &f2) {
	const float cl = sqrtf(pl * G / rl), cr = sqrtf(pr * G / rr);
	const float sl = std::min(ul - cl, ur - cr), sr = std::max(ul + cl, ur + cr);
	const float ml = rl * (sl - ul), mr = rr * (sr - ur);
	const float sm = ((pr - pl) + (ul * ml - ur * mr)) / (ml - mr);
	const bool left = sm >= 0;
	const float r = left ? rl : rr, u = left ? ul : ur, p = left ? pl : pr, s = left ? sl : sr, ms = left ? ml : mr;
	const float e = p * (1 / (G - 1)) + (left ? r * u * u : u * u * r) * 0.5f;
	const float a = r * u, b = p + u * a, c = u * (p + e);
	if (left ? sl < 0 : sr > 0) {
		const float star = ms / (s - sm), es = (e / r + (sm - u) * (p / ms + sm)) * star;
		f0 = a + s * (star - r);
		f1 = b + s * (star * sm - a);
		f2 = c + s * (es - e);
	} else {
		f0 = a, f1 = b, f2 = c;
	}
}

float Engine::valve(float at, float from, float to, float snap) {
	const float x = (at - from) / (to - from);
	if (x <= 0 || x >= 1)
		return 0;
	const float lift = powf(sinf(x * PI), 1.3f);
	// Once a real valve is a quarter of its width open, the port behind it lets no more through.
	return snap > 0 ? tanhf(lift * snap) / tanhf(snap) : lift;
}

// Where in its cycle something is, 0 to 720. As fmod(), which takes much longer. All of these sums come out even.
static inline float in_cycle(double angle) {
	double left = angle - double(int64_t(angle * (1 / 720.0))) * 720.0;
	if (left < 0)
		left += 720.0;
	else if (left >= 720.0)
		left -= 720.0;
	return float(left);
}

float Engine::since_bang(const Cylinder &c) const {
	const float at = in_cycle(angle + 1440.0 - double(c.at));
	return two_stroke && at >= 360 ? at - 360 : at;
}

// What the gas does in a pipe that widens or narrows. PipeGas just moved it on as if it were straight, so this
// starts again from how it was before.
void Engine::move_horn(Pipe &q) {
	const float h = dt / q.dx, least = 0.05f * P0 / (G - 1);
	const float slowly = 1 - expf(-2 * PI * 60 * dt), wool = q.soak * dt / (1 + q.soak * dt);
	const size_t first = size_t(q.first), n = size_t(q.n);
	const float *f0 = &pipe_gas.f0[first], *f1 = &pipe_gas.f1[first], *f2 = &pipe_gas.f2[first];
	const float *was_r = q.was.data(), *was_m = was_r + n, *was_e = was_m + n, *was_slow = was_e + n;
	for (size_t k = 0; k < n; k++) {
		const float a = q.wide[k], b = q.wide[k + 1], middle = 0.5f * (a + b), rub = 2 * q.rub / sqrtf(4 * middle / PI) * dt;
		const float before = (G - 1) * (was_e[k] - 0.5f * was_m[k] * was_m[k] / was_r[k]);
		const float r = std::max(was_r[k] - h * (b * f0[k + 1] - a * f0[k]) / middle, 0.02f);
		// The slanted wall pushes on the gas along the pipe.
		const float m = was_m[k] - h * (b * f1[k + 1] - a * f1[k] - before * (b - a)) / middle;
		const float e = was_e[k] - h * (b * f2[k + 1] - a * f2[k]) / middle;
		float u = m / r, heat = std::min(std::max(e - 0.5f * m * u, least), r * CV * 3500);
		u = std::min(std::max(u, -1800.0f), 1800.0f);
		u /= 1 + rub * fabsf(u);
		const float steady = was_slow[k] + slowly * (u - was_slow[k]);
		if (int(k) >= q.wool_from)
			u -= (u - steady) * wool;
		const float w = rub * (fabsf(u) + 8), temp = heat / (r * CV);
		heat = r * CV * (temp + (q.wall - temp) * w / (1 + w));
		pipe_gas.r[first + k] = r;
		pipe_gas.m[first + k] = r * u;
		pipe_gas.e[first + k] = heat + 0.5f * r * u * u;
		pipe_gas.slow[first + k] = steady;
	}
}

// Both wheels of a turbo. The hot one is a hole that the gas has to squeeze through, which holds back every bang
// and lets it out more evenly. The cold one follows the pressure that the drivetrain asks for, but as slowly as the
// air in its pipes, so what the cylinders swallow can be heard at its mouth.
void Engine::move_turbo(const Controls &wanted) {
	Blower &o = blower;
	const float most = std::max(o.push, 1.0f), asked = wanted.has_sim ? wanted.boost_bar * 1e5f : spool * o.push;
	const float share = std::max(asked / most, 0.0f), full = std::clamp((share - 0.7f) / 0.3f, 0.0f, 1.0f);
	const float follow = dt * 60;
	o.spin += ((wanted.spin >= 0 ? wanted.spin : sqrtf(share)) - o.spin) * follow;
	o.wasted += ((wanted.spin >= 0 ? wanted.wasted : full * gas) - o.wasted) * follow;
	driven = 0;
	for (const Wheel &w : wheels) {
		Volume &a = volumes[size_t(w.a)], &b = volumes[size_t(w.b)];
		const float ta = a.energy * (1 / CV) / a.mass, tb = b.energy * (1 / CV) / b.mass;
		const float pa = a.energy * (G - 1) / a.litres, pb = b.energy * (G - 1) / b.litres;
		// A wheel that turns fast throws the gas back outwards, where it came from.
		const float wheel = hole(pa, ta, pb, tb, w.throat * (1 - 0.22f * std::min(o.spin * o.spin, 1.3f)));
		const float gate = hole(pa, ta, pb, tb, w.gate * std::clamp(o.wasted, 0.0f, 1.0f));
		// What turns it is gone from the gas behind it.
		const float work = wheel > 0 ? 0.65f * CP * ta * (1 - powf(pb / pa, (G - 1) / G)) * wheel : 0;
		const float heat = (wheel > 0 ? ta : tb) * CP * (wheel + gate);
		a.dm -= wheel + gate;
		a.de -= heat;
		b.dm += wheel + gate;
		b.de += heat - work;
		driven += work;
	}
	if (o.from < 0)
		return;
	Volume &in = volumes[size_t(o.from)], &out = volumes[size_t(o.to)];
	const float pressure = out.energy * (G - 1) / out.litres;
	// The more flows through it the less it squeezes. On average it still gives what is asked for.
	const float drops = 0.3e5f / o.full;
	// Above 2 bar so much air is on its way that it can't start and stop with every cut of the limiter. If it could, it
	// would swing in the snorkel, louder than the engine.
	const float light = 1 - 0.9f * std::clamp(o.push / 1e5f - 2, 0.0f, 1.0f);
	o.flow += (1e5f + asked - pressure - drops * (o.flow - o.steady)) * (dt * 0.004f * light);
	o.flow = std::clamp(o.flow, -o.full, 2 * o.full);
	o.steady += (o.flow - o.steady) * (dt * 8);
	const float heat = o.flow * CP * (o.flow > 0 ? out.wall : out.energy * (1 / CV) / out.mass);
	out.dm += o.flow;
	out.de += heat;
	in.dm -= o.flow;
	in.de -= o.flow * CP * (in.energy * (1 / CV) / in.mass);
}

// The metal: many close notes that die out quickly.
void Engine::bells(Bells &to, int notes, float low, float high, float lasts, float dark) {
	std::vector<float> loud(static_cast<size_t>(notes));
	float all = 0;
	for (float &l : loud) {
		l = bell();
		all += l * l;
	}
	const float even = 1 / sqrtf(all);
	for (float l : loud) {
		const float tone = low * powf(high / low, random());
		const float fade = (random() * 0.9f + 0.4f) * lasts * powf(low / tone, 0.4f);
		to.add(rate, tone, fade, l * even * powf(low / tone, dark));
	}
}

// What stays the same in every step.
void Engine::get_ready() {
	follow_crank = 1 - expf(-dt * (1 / 0.012f));
	follow_rush = 1 - expf(-dt * (2 * PI * 5000));
	// As loud as in engine_sim.c, which takes 128000 steps a second.
	loud_rush = sqrtf(rate * (1 / 128000.0f));
	cools = powf(bore, -0.2f);
	for (Mouth &o : mouths) {
		o.slow = sqrtf(o.area * (1 / PI)) * 0.61f;
		o.wide = sqrtf(o.area * (4 / PI));
	}
}

void Engine::step(const Controls &wanted, float *air, float &knock_shared) {
	const bool cranking = wanted.cranking && !wanted.running;
	const float rpm = cranking ? 245.0f : std::max(wanted.rpm, 0.0f);
	const float share = std::clamp((rpm - idle) / (redline - idle), 0.0f, 1.0f);
	omega += (rpm * 6.0f - omega) * follow_crank;
	gas += (std::clamp(wanted.running ? wanted.gas : cranking ? 0.25f : 0.0f, 0.0f, 1.0f) - gas) * (dt * (1 / 0.018f));
	const float push = std::clamp((omega * (1 / 6.0f) - boost_from) / (boost_full - boost_from), 0.0f, 1.0f) * gas;
	spool += (push - spool) * (dt / (push > spool ? 0.28f : 0.10f));
	const float turning = omega * (swing + 1);
	angle += double(turning) * double(dt);
	if (angle > 720.0 * 1e6)
		angle -= 720.0 * 1e6;
	rush_now += follow_rush * (loud_rush * bell() - rush_now);

	for (Volume &v : volumes) {
		v.dm = v.de = 0;
		if (v.fixed) {
			// Only behind the turbo is there more than the air outside.
			const float p = wanted.has_sim && v.push > 0 ? (wanted.boost_bar + 1) * 1e5f : spool * v.push + 1e5f;
			v.energy = v.litres * p * (1 / (G - 1));
			v.mass = v.litres * p * (1 / R) / v.wall;
		}
	}
	for (Volume &v : volumes) {
		if (v.under < 0)
			continue;
		// The piston goes up and the room under it grows. The gas in there works on it too, but so little that
		// the torque leaves it out.
		const float a = since_bang(cylinders[size_t(v.under)]) * RADIAN, sa = sinf(a);
		const float down = crank + conrod - crank * cosf(a) - sqrtf(conrod * conrod - crank * crank * sa * sa);
		const float now = v.dead + piston * (stroke - down);
		v.energy *= powf(v.litres / now, G - 1);
		v.litres = now;
	}
	for (Cylinder &c : cylinders)
		c.dm = c.de = c.df = 0;

	pipe_gas.flow();
	const float rough_air = rush * rush_now + 1; // The rush past a valve is rough.
	for (const Pipe &q : pipes) {
		for (int side = 0; side < 2; side++) {
			const size_t k = size_t(q.first + (side ? q.n - 1 : 0)), face = size_t(q.first + (side ? q.n : 0));
			const float away = side ? 1.0f : -1.0f, wide = q.at_end(side);
			const float r = pipe_gas.r[k], u = pipe_gas.m[k] / r * away, ruu = r * u * u;
			const float e = pipe_gas.e[k], p = (e - ruu * 0.5f) * (G - 1), c = sqrtf(p * G / r), rc = r * c;
			float f0, f1, f2; // Counted towards the end of the pipe.
			if (q.kind[side] == 'v') {
				Volume &v = volumes[size_t(q.to[side])];
				hllc(r, u, p, v.mass / v.litres, 0, v.energy * (G - 1) / v.litres, f0, f1, f2);
				v.dm += wide * f0;
				v.de += wide * f2;
			} else if (q.kind[side] == 'o') {
				// The air outside is pushed along, so high notes leave and low ones bounce back.
				Mouth &o = mouths[size_t(q.to[side])];
				o.press += dt / (dt + o.slow / c) * (u - o.press);
				const float pg = std::max((u - o.press) * rc + P0, 0.3f * P0);
				if (u < c) {
					const float rg = u > 0 ? powf(pg / p, 1 / G) * r : P0 / (R * T0);
					hllc(r, u, p, rg, (p - pg) / rc + u, pg, f0, f1, f2);
				} else {
					f0 = r * u;
					f1 = ruu + p;
					f2 = (e + p) * u;
				}
				o.q = wide * f0;
				o.u = u;
				o.density = r;
			} else {
				Cylinder &y = cylinders[size_t(q.to[side])];
				const float turned = since_bang(y);
				const bool in = q.kind[side] == 'i';
				const float area = in ? intake * 1e-4f * valve(turned, ivo, ivc, snap) : exhaust * 1e-4f * valve(turned, evo, evc, snap);
				float md = 0, heat = 0;
				if (area > 0) {
					const float ct = y.energy * (1 / CV) / y.mass, pt = p * (1 / R) / r;
					md = hole(y.p, ct, p, pt, area) * rough_air;
					heat = (md > 0 ? ct : pt) * CP;
					y.dm -= md;
					y.de -= heat * md;
					if (in)
						y.df -= md;
					else if (md > 0)
						y.df -= y.fresh * md / y.mass;
				}
				const float ub = std::max(-md / (wide * r), c * -0.95f);
				f0 = -md / wide;
				f1 = std::max((u - ub) * rc + p, p * 0.2f) + r * (ub * ub);
				f2 = f0 * heat;
			}
			pipe_gas.f0[face] = away * f0;
			pipe_gas.f1[face] = f1;
			pipe_gas.f2[face] = away * f2;
		}
	}
	for (Pipe &q : pipes) {
		float *to = q.was.data();
		if (!q.wide.empty())
			for (const std::vector<float> *list : { &pipe_gas.r, &pipe_gas.m, &pipe_gas.e, &pipe_gas.slow })
				to = std::copy_n(list->begin() + q.first, q.n, to);
	}
	pipe_gas.settle();
	for (Pipe &q : pipes)
		if (!q.wide.empty())
			move_horn(q);

	for (Cylinder &y : cylinders) {
		if (y.from < 0)
			continue;
		Volume &v = volumes[size_t(y.from)];
		const float area = valve(since_bang(y), ivo, ivc, snap) * intake * 1e-4f;
		y.came = 0;
		if (area > 0) {
			const float ct = y.energy / (y.mass * CV), vt = v.energy / (v.mass * CV);
			y.came = hole((G - 1) * v.energy / v.litres, vt, y.p, ct, area) * rough_air;
			const float heat = CP * (y.came > 0 ? vt : ct);
			y.dm += y.came;
			y.de += y.came * heat;
			y.df += y.came > 0 ? y.came : y.came * y.fresh / y.mass;
			v.dm -= y.came;
			v.de -= y.came * heat;
		}
	}

	for (Gap &g : gaps) {
		Volume &a = volumes[size_t(g.a)], &b = volumes[size_t(g.b)];
		const float ta = a.energy * (1 / CV) / a.mass, tb = b.energy * (1 / CV) / b.mass;
		// A throttle opens much more in the first bit of the pedal than in the last.
		if (g.reed) {
			// Bent open by 5 kilopascal.
			g.area = g.open * std::clamp((a.energy / a.litres - b.energy / b.litres) * (G - 1) / 5000, 0.0f, 1.0f);
		} else if (g.gas != gas) {
			g.gas = gas;
			g.area = g.closed == g.open ? g.open : powf(g.open / g.closed, gas) * g.closed;
		}
		const float md = hole(a.energy * (G - 1) / a.litres, ta, b.energy * (G - 1) / b.litres, tb, g.area);
		const float heat = (md > 0 ? ta : tb) * CP * md;
		a.dm -= md;
		a.de -= heat;
		b.dm += md;
		b.de += heat;
	}
	if (!wheels.empty() || blower.from >= 0)
		move_turbo(wanted);
	if (bang_left > 0) {
		// It swells and dies down, so it doesn't click. The same energy as a steady push.
		volumes[size_t(pop_at)].de += sinf((1 - bang_left / bang_lasts) * PI) * (bang * (PI / 2));
		bang_left -= dt;
	}
	for (Volume &v : volumes) {
		if (v.fixed)
			continue;
		v.mass = std::max(v.mass + v.dm * dt, v.litres * (0.05f * P0 / (R * 1500)));
		v.energy = std::max(v.energy + v.de * dt, v.litres * (0.05f * P0 / (G - 1)));
		v.energy += (v.wall - v.energy * (1 / CV) / v.mass) * (dt * CV * (v.mass * v.walls));
	}

	// A cold or broken engine runs rough and misses some bangs.
	const float cold = std::max(0.6f - wanted.warmth, 0.0f) * 0.14f, hurt = (1 - wanted.condition) * 0.18f;
	const float spread = (hurt + rough_off) + ((rough - rough_off) * gas + cold);
	const float missed = std::min(missed_off * (1 - gas) + wanted.misfire, 0.85f);
	const bool antilag = wanted.antilag && wanted.running;
	const float begins = diesel ? (antilag ? 24.0f : -4.0f) : (8 - omega * (1 / (6.0f * 700.0f))) * gas + (antilag ? 8.0f : -20.0f);
	const float lasts = 75 - gas * (diesel ? 30.0f : 15.0f);
	const float strong = (wanted.condition * 0.3f + 0.7f) * (diesel ? gas * 1.2e6f + 0.5e6f : 2.55e6f);
	// Faster pistons stir the gas more. The last number is 2.28 times how fast they go on average.
	const float stirred = powf(stroke * 1.266666688024997711181640625e-2f * omega + 2, 0.8f) * 3.26f;
	const float radians = turning * RADIAN;
	float torque = 0;
	knock_shared = 0;
	for (Cylinder &y : cylinders) {
		double turned = angle + 1080.0 - double(y.at);
		int64_t cycle = int64_t(turned * (1 / 720.0)); // Never below 0.
		float deg = float(turned - double(cycle) * 720.0) - 360.0f; // 0 is the top before the bang.
		if (two_stroke) {
			turned = angle + 540.0 - double(y.at);
			cycle = int64_t(turned * (1 / 360.0));
			deg = float(turned - double(cycle) * 360.0) - 180.0f;
		}
		if (cycle != y.cycle) {
			y.cycle = cycle;
			y.lit = false;
			y.burnt = 0;
		}
		const float a = deg * RADIAN, sa = sinf(a), ca = cosf(a);
		const float side = crank * crank * sa, root = sqrtf(conrod * conrod - side * sa);
		const float vol = ((crank + conrod) - (crank * ca + root)) * piston + clear;
		const float lever = (side * ca / root + crank * sa) * piston;
		if (!y.lit && deg > begins - 12 && deg < 90) {
			y.lit = true;
			float good = std::max(spread * bell() + 1, 0.0f);
			const bool fires = wanted.spark && wanted.running;
			if (!fires || random() < missed) {
				// What doesn't burn here collects in the hot exhaust, and may burn there.
				good = fires ? 0.12f * random() : 0.0f;
				if (wanted.running)
					fuel += y.fresh * 2.55e6f;
			}
			y.bang = good;
			// With the pedal up at high revs only part of the fuel still comes.
			y.heat = y.strength * y.fresh * (strong * good);
			if (antilag || (gas < 0.2f && share > 0.3f))
				fuel += y.fresh * (antilag ? 0.45f * 2.55e6f : 0.25f * 2.55e6f);
			y.start = begins + spread * 35.35524749755859375f * six(); // 25 bell()s.
			y.length = lasts * std::max(spread * 1.41421f * six() * 0.6f + 1, 0.6f);
			if (pop_at >= 0 && (pops > 0 || antilag) && bang_left <= 0 && fuel > 60 && random() < (antilag ? 0.22f : glow * pops * 0.09f)) {
				const float first = random(), second = random();
				const float burns = (first * 0.3f * second + 0.05f) * std::min(fuel, 900.0f);
				const float takes = random() * 0.0015f + 0.0012f;
				bang = burns / takes;
				if (!wheels.empty()) // It goes off behind the wheel, where everything else is softer now.
					bang *= 0.4f;
				bang_left = bang_lasts = takes;
				fuel *= 0.3f;
				bangs++;
			}
		}
		if (y.lit && deg > y.start && y.burnt < 0.999f && deg < 120) {
			const float x = (deg - y.start) / y.length, left = expf(x * x * (x * -5)), b = 1 - left;
			y.energy += (b - y.burnt) * y.heat;
			y.burnt = b;
			if (left < 1 - 0.98f)
				y.fresh = 0;
		}
		const float temp = y.energy * (1 / CV) / y.mass;
		const float walls_now = bore * PI * (vol / piston) + piston * 2;
		const float loss = stirred * (powf(y.p * 0.001f, 0.8f) * cools) * (walls_now * powf(temp, -0.55f) * (temp - 460));
		y.energy += dt * (y.de - radians * y.p * lever - loss);
		y.mass += dt * y.dm;
		y.fresh += dt * y.df;
		y.mass = std::max(y.mass, vol * (0.05f * P0 / (R * 1500)));
		y.fresh = std::min(std::max(y.fresh, 0.0f), y.mass);
		y.energy = std::max(y.energy, vol * (0.05f * P0 / (G - 1)));
		const float p = y.energy * (G - 1) / vol;
		y.knock = rate * piston * (p - y.p);
		knock_shared += y.knock;
		y.p = p;
		torque += (p - P0) * lever;
		// A valve that lands on its seat ticks.
		const float before = deg - turning * dt;
		for (float closes : { ivc - 720.0f, evc - 720.0f, ivc, evc })
			if (before < closes && deg >= closes && !two_stroke)
				click += (random() * 0.9f + 0.5f) * y.strength;
		if (two_stroke && before < evc - 360 && deg >= evc - 360) // Only those of the exhaust, if it has any.
			click += (random() * 0.9f + 0.5f) * y.strength;
	}
	fuel *= 1 - dt * 3.0f;
	// The exhaust is only hot enough for bangs just after hard work.
	const float work = antilag ? 1.0f : gas * std::clamp(share * 1.6f - 0.3f, 0.0f, 1.0f);
	glow += (work - glow) * dt / (work > glow ? 0.25f : 0.55f);
	// Every bang speeds the crank up a little, and squeezing the next one slows it down.
	torque_mean += (torque - torque_mean) * (dt * 12);
	swing += ((torque - torque_mean) / (inertia * std::max(omega * RADIAN, 30.0f)) - swing * 25) * dt;
	swing = std::clamp(swing, -0.08f, 0.08f);
	swinging = swing;

	if (!air) {
		// Nobody listens to what follows, but the luck goes on as if.
		for (size_t i = 0; i < mouths.size() * 6; i++) {
			luck ^= luck << 13;
			luck ^= luck >> 7;
			luck ^= luck << 17;
		}
		return;
	}
	*air = 0;
	for (Mouth &o : mouths) {
		float sound = rate * (1 / (4 * PI)) * (o.q - o.last); // Pascal at one metre.
		o.last = o.q;
		// The torn air behind the pipe hisses, most while a pulse comes out.
		const float speed = fabsf(o.u), f = speed * 0.35f / o.wide, far = dt * (f + 60);
		o.near += (six() * (1.41421f * 0.5f) * sqrtf(rate / (f + 160)) - o.near) * std::min(far * (2 * PI), 0.9f);
		o.far += (o.near - o.far) * std::min(far * (PI / 2), 0.9f);
		sound += o.u * o.u * speed * (0.0035f * (1 / 340.0f)) * hiss * o.wide * o.density * (o.near - o.far);
		*air += o.gain * sound;
	}
	if (cranking) {
		// The little gear of the starter whines, softer than the engine itself.
		starter = fmodf(starter + dt * (swing * 1200 + 520), 1.0f);
		*air += sinf(2 * PI * starter) * (top * 0.15f);
	}
}

} // namespace live
