#include "live_core.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstring>
#include <string_view>

namespace live {

static constexpr float G = 1.35f, R = 287.0f, P0 = 101325.0f, PI = 3.14159265f;
static constexpr float CV = R / (G - 1.0f);
static constexpr int MOST_CELLS = 256;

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

bool Engine::load(const std::string &recipe, float new_rate, bool fine) {
	*this = Engine();
	rate = new_rate;
	dt = 1.0f / rate;
	// The fastest wave may cross about half a cell in one step.
	const float cell = 1000.0f * dt / 0.55f;
	// How far the gas may get in a second. Cold gas is slower, so its cells can be smaller.
	auto fastest = [fine](const Pipe &q) { return !fine ? 1600.0f : q.wall < 400 ? 900.0f : 1300.0f; };
	auto cell_of = [&](const Pipe &q) { return !fine ? cell : (q.wall < 400 ? 950.0f : 1150.0f) * dt; };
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
			c.full = c.strength;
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
			q.n = std::clamp(int(lroundf(metres / cell_of(q))), 2, MOST_CELLS);
			q.dx = metres / q.n;
			// A wave of hot gas may not jump over a whole cell in one step. At the low rate of a slow phone,
			// the shortest pipes are too short for that, and get a little longer. Better rates stay as they are.
			if (rate < 31000)
				q.dx = std::max(q.dx, fastest(q) * dt);
			q.area = area * 1e-4f;
			end(a, q.kind[0], q.to[0]);
			end(b, q.kind[1], q.to[1]);
			q.first = pipe_gas.add(q.n, P0 / (R * q.wall), P0 / (G - 1), dt, q.dx, q.area, q.rub, q.soak, q.wall);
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
			q.n = std::clamp(int(lroundf(metres / cell_of(q))), 2, MOST_CELLS);
			q.dx = std::max(metres / q.n, rate < 31000 ? fastest(q) * dt : 0.0f);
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
			q.was.assign(size_t(q.n) * 4, 0);
			q.first = pipe_gas.add(q.n, P0 / (R * q.wall), P0 / (G - 1), dt, q.dx, q.area, q.rub, q.soak, q.wall);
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
		} else if (word == "wheel") {
			// The hot wheel of a turbo: from, to, and the square centimetres of its throat and its wastegate.
			Wheel w;
			s >> w.a >> w.b >> w.throat >> w.gate;
			w.throat *= 1e-4f;
			w.gate *= 1e-4f;
			wheels.push_back(w);
		} else if (word == "blower") {
			// Its cold wheel: from which room, into which one, the litres of that, and grams per second at the most. What
			// was endless air at some pressure is a room then.
			s >> blower.from >> blower.to >> blower.litres >> blower.full;
			if (size_t(blower.from) >= volumes.size() || size_t(blower.to) >= volumes.size() || !(blower.litres > 0) || !(blower.full > 0))
				return false;
			blower.full *= 1e-3f;
			Volume &v = volumes[size_t(blower.to)];
			blower.push = v.push;
			v.fixed = false;
			v.walls = 20;
			v.litres = blower.litres * 1e-3f;
			v.energy = P0 * v.litres / (G - 1);
			v.mass = P0 * v.litres / (R * v.wall);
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
	pipe_gas.finish(dt);
	idle *= turns, redline *= turns, boost_from *= turns, boost_full *= turns;
	for (const Pipe &q : pipes)
		for (int side = 0; side < 2; side++) {
			const size_t most = q.kind[side] == 'v' ? volumes.size() : q.kind[side] == 'o' ? mouths.size() : cylinders.size();
			if (size_t(q.to[side]) >= most)
				return false;
			if (q.kind[side] == 'o')
				mouths[q.to[side]].area = q.at_end(side);
		}
	for (const Gap &g : gaps)
		if (size_t(g.a) >= volumes.size() || size_t(g.b) >= volumes.size())
			return false;
	for (const Wheel &w : wheels)
		if (size_t(w.a) >= volumes.size() || size_t(w.b) >= volumes.size())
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
				const float least = fastest(q) * q.area * dt;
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
	get_ready();

	// Every cylinder sits in another place.
	bells(block, 48, 350, 5000, 0.007f, 0.75f);
	own.resize(cylinders.size());
	for (Bells &b : own)
		bells(b, 16, 450, 5000, 0.005f, 0.7f);
	bells(pipe_steel, 32, 260, 2600, 0.012f, 0.9f);
	bells(valves, 48, 650, 3800, 0.004f, 0.85f);
	delay.assign(size_t(rate * 0.012f) + 8, 0);
	return true;
}

float Engine::sample(const Controls &wanted) {
	float air = 0, shared = 0;
	step(wanted, &air, shared);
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
	float before = 0, before_in = 0;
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
		c.strength = c.full * fed;
	step(wanted, nullptr, to.shared);
	rough_off = lent_rough;
	missed_off = lent_missed;
	for (Cylinder &c : cylinders)
		c.strength = c.full; // Dividing would leave it a hair off each time, and that adds up.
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
	to.driven = driven / (blower.full * 6e4f);
	to.drawn = blower.flow / blower.full;
	to.gas = gas;
	if (!std::isfinite(to.exhaust) || !std::isfinite(to.intake) || !std::isfinite(to.shared)) {
		broken = true;
		to = Sources();
	}
}

// Measured with all built in engines standing still: it grows with the opening that it comes out of and with the
// rate, and hardly with anything else. A running engine has up to twice as much of it as one that stands still, and
// that is what this gives.
void Engine::rounding(float &exhaust, float &intake) const {
	float power[2] = { 0, 0 };
	for (size_t i = 0; i < mouths.size(); i++) {
		bool in = false;
		for (const Pipe &q : pipes)
			for (int side = 0; side < 2; side++)
				in = in || (q.kind[side] == 'o' && size_t(q.to[side]) == i && q.wall < 400);
		power[in] += mouths[i].gain * mouths[i].gain * powf(mouths[i].area * (1 / 27e-4f), 1.5f);
	}
	const float usual = 0.0008f * powf(rate / 48000, 0.83f);
	exhaust = usual * sqrtf(power[0]);
	intake = usual * sqrtf(power[1]);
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
		c.intake_lift = valve(c.crank_deg, ivo, ivc, 0);
		c.exhaust_lift = valve(c.crank_deg, evo, evc, 0);
		c.pressure_pa = y.p;
		c.temp_k = y.energy / (y.mass * CV);
		c.burnt = y.burnt;
		c.bang = y.bang;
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
			const int cell = q.first + k;
			const float u = pipe_gas.m[cell] / pipe_gas.r[cell];
			to.velocity_mps[at] = u;
			to.pressure_pa[at] = (G - 1) * (pipe_gas.e[cell] - 0.5f * pipe_gas.m[cell] * u);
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
			const float into = pipe_gas.f0[size_t(q.first + (side ? q.n : 0))] * (side ? 1.0f : -1.0f) * q.at_end(side);
			if (q.kind[side] == 'i')
				out.intake_kg_s += into;
			else
				out.exhaust_kg_s -= into;
		}
	return out;
}

} // namespace live
