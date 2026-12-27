#include "real_voice.hpp"

#include <algorithm>
#include <cmath>

#include "parallel.hpp"
#include "recordings.hpp"

namespace ngen {

static constexpr float PI = 3.14159265f;

// How far a low pass goes in one sample.
static float part_of(float tone, float rate) {
	return 1 - std::exp(-2 * PI * tone / rate);
}

// Reads between the samples with a curve through four of them. A straight line would dull the sound
// more and less as the delay moves, which can be heard.
static float read(const std::vector<float> &line, size_t at, float late) {
	const size_t size = line.size();
	const float place = float(at) + float(size) - late;
	const size_t first = size_t(place);
	const float t = place - float(first);
	const float a = line[(first + size - 1) % size], b = line[first % size], c = line[(first + 1) % size], d = line[(first + 2) % size];
	return b + 0.5f * t * (c - a + t * (2 * a - 5 * b + 4 * c - d + t * (3 * (b - c) + d - a)));
}

// A recording at our rate, from so many samples after its start. Fast above 1 is a smaller thing, which
// rings higher and shorter.
static std::vector<float> play_back(const Recording &from, float rate, float fast, size_t skip) {
	const float step = Recording::RATE / rate * fast;
	std::vector<float> out;
	// What this rate can't hold has to go first.
	const float keep = std::min(1.0f, 1 / step);
	const int reach = int(std::ceil(8 / keep));
	for (size_t i = skip;; i++) {
		const float place = float(i) * step;
		const int middle = int(place);
		if (middle >= int(from.count))
			return out;
		float sum = 0;
		for (int j = std::max(0, middle - reach + 1); j <= std::min(int(from.count) - 1, middle + reach); j++) {
			const float x = float(j) - place, turn = PI * x * keep;
			const float wave = std::fabs(turn) < 1e-4f ? 1.0f : std::sin(turn) / turn;
			sum += float(from.samples[j]) * wave * (0.5f + 0.5f * std::cos(PI * x / float(reach + 1)));
		}
		out.push_back(sum * keep * step * from.loud);
	}
}

// The same recording for the side: every echo in it comes from a direction of its own, a little one after the other.
static std::vector<float> from_around(std::vector<float> ring, float rate) {
	uint32_t luck = 2463534242u;
	auto direction = [&] {
		luck ^= luck << 13, luck ^= luck >> 17, luck ^= luck << 5;
		return float(luck) / 2147483648.0f - 1;
	};
	const float each = 0.0017f * rate;
	float from = direction(), to = -from, t = 0;
	for (float &sample : ring) {
		sample *= 1.6f * (from + (to - from) * t * t * (3 - 2 * t));
		if ((t += 1 / each) >= 1) {
			t -= 1, from = to;
			// Mostly from the other side than the one before, so that neither ear gets more.
			to = 0.5f * direction() - 0.6f * from;
			to += to < 0 ? -0.25f : 0.25f;
		}
	}
	return ring;
}

// From one sound to another that is as loud but has nothing to do with it, without a dip on the way.
static float turned(float from, float to, float share) {
	return std::sqrt(std::max(1 - share * share, 0.0f)) * from + share * to;
}

static float next_noise(uint64_t &luck) {
	luck ^= luck << 13;
	luck ^= luck >> 7;
	luck ^= luck << 17;
	return float(int32_t(luck >> 32)) * (1.0f / 2147483648.0f);
}
float RealVoice::noise() { return next_noise(luck); }
float RealVoice::side_noise() { return next_noise(side_luck); }

void RealVoice::Scatter::make(float rate, float size) {
	// No two of them fit into each other.
	const float ms[5] = { 1.13f, 1.97f, 3.41f, 5.23f, 7.89f };
	for (size_t i = 0; i < ways.size(); i++)
		ways[i].assign(size_t(ms[i] * 0.001f * size * rate) | 1, 0);
}

float RealVoice::Scatter::pass(float in) {
	constexpr float BACK = 0.62f;
	for (size_t i = 0; i < ways.size(); i++) {
		float &old = ways[i][at[i]];
		const float in_way = in + BACK * old;
		in = old - BACK * in_way;
		old = in_way;
		at[i] = at[i] + 1 == ways[i].size() ? 0 : at[i] + 1;
	}
	return in;
}

bool RealVoice::load(const EngineSpec &spec, float new_rate) {
	const RealMix kept = mix;
	const bool kept_recorded = recorded;
	const Place kept_where = where;
	const float kept_recordings = recordings;
	const bool kept_light = light;
	*this = RealVoice();
	mix = kept;
	recorded = kept_recorded;
	where = kept_where;
	recordings = kept_recordings;
	light = kept_light;
	rate = new_rate;
	if (!gas.load(make_real_recipe(spec), rate, light))
		return false;
	float noise_out = 0, noise_in = 0;
	gas.rounding(noise_out, noise_in);
	quiet_exhaust.make(rate, noise_out), quiet_intake.make(rate, noise_in);
	hissing = light ? std::sqrt(rate / 48000) : 1;
	if (light)
		air.reserve(16384);
	turbo = spec.turbo.boost_bar > 0 && spec.turbo.kind == Charger::Turbo;
	if (turbo)
		beat.reserve(16384), breath.reserve(16384);
	top = spec.voice.real_top > 0 ? float(spec.voice.real_top) : 1;
	const float parts = std::sqrt(float(spec.voice.rattle));
	metal = float(spec.voice.metal) * parts;
	valve_noise = float(spec.voice.valve_noise) * parts;
	bite = float(std::clamp(spec.voice.bite, 0.0, 4.0));
	rushing = float(std::clamp(spec.voice.rush, 0.0, 2.0));
	exhaust_line.assign(size_t(rate * 0.004f) + 8, 0);
	intake_line = exhaust_line;
	ground_line.assign(size_t(rate * 0.012f) + 8, 0);

	// A block has far more notes than the ear can tell apart, and none that lasts. The bigger it is
	// the lower they start.
	const float low = 420 * std::cbrt(2.0f / std::max(float(spec.litres()), 0.2f));
	auto bells = [&](live::Bells &to, int notes, float from, float until, float damping, float dark) {
		float all = 0;
		std::vector<float> loud(static_cast<size_t>(notes));
		for (float &l : loud) {
			l = noise() + noise() + noise();
			all += l * l;
		}
		for (int i = 0; i < notes; i++) {
			const float tone = from * std::pow(until / from, (float(i) + 0.5f + 0.5f * noise()) / float(notes));
			to.add(rate, tone, 1 / (PI * tone * damping * (1 + 0.5f * noise())), loud[size_t(i)] / std::sqrt(all) * std::pow(from / tone, dark));
		}
	};
	bells(block, 64, low, 6500, 0.05f, 0.5f);
	bells(ticks, 48, 900, 6000, 0.05f, 0.6f);
	bells(starter_metal, 28, 480, 5200, 0.07f, 0.4f);
	own.resize(size_t(gas.cylinder_count()));
	for (live::Bells &b : own)
		bells(b, 16, low * 1.3f, 6000, 0.05f, 0.5f);

	// Walls, trees and other cars. The lengths share no factor, so the echoes never line up.
	const float metres[8] = { 5.3f, 7.9f, 11.2f, 14.9f, 19.7f, 24.1f, 30.8f, 37.6f };
	for (size_t i = 0; i < echoes.size(); i++)
		echoes[i].line.assign(size_t(metres[i] / 343 * rate) | 1, 0);

	float cm2 = 0, quiet = 0;
	for (const ExhaustPart &p : spec.exhaust)
		if (p.kind == ExhaustPart::Tail || p.kind == ExhaustPart::Open) {
			cm2 = std::max(cm2, float(p.cm2));
			quiet = std::max(quiet, float(p.box_m) + 0.05f * float(p.chamber_litres + p.second_litres));
		}
	boxed = std::clamp(quiet / 0.8f, 0.0f, 1.0f);
	silencer.make(rate, 1.7f);
	bay.make(rate, 1);

	if (recorded) {
		// A wide pipe rings lower than a narrow one, and a silencer hides most of its ringing.
		const float fast = std::clamp(std::sqrt(30 / std::max(cm2, 1.0f)), 0.6f, 1.6f);
		pipe.add(play_back(PIPE_OPEN, rate, fast, 0));
		pipe.add(play_back(PIPE_BOXED, rate, fast, 0));
		pipe_loud[0] = mix.pipe * (0.45f - 0.28f * boxed);
		pipe_loud[1] = mix.pipe * 0.32f * boxed;
		if (light)
			extra_late = Convolver::LATE - std::min(Convolver::LATE, size_t(float(Convolver::LATE) * rate / 48000));
		// What came straight at the microphone is the engine itself, so that is left out.
		const size_t straight = size_t(0.0015f * rate) + Convolver::LATE - extra_late;
		// How loud the walls are beside the sound that comes straight, and how long a big room rings: the time
		// until a millionth of it is left, as measured in the recording.
		struct Room {
			const Recording &recording;
			float walls, ground, seconds;
		};
		const Room rooms[3] = { { STREET, 1.2f, 0.35f, 0 }, { GARAGE, 0.75f, 0.45f, 1.0f }, { TUNNEL, 0.38f, 0.5f, 1.3f } };
		const Room &room = rooms[size_t(where)];
		walls_loud = room.walls, ground_loud = room.ground;
		if (room.seconds > 0) {
			const float metres_there[8] = { 9.7f, 12.1f, 14.3f, 17.9f, 20.3f, 23.9f, 27.1f, 31.3f };
			for (size_t i = 0; i < tail.size(); i++) {
				tail[i].line.assign(size_t(metres_there[i] / 343 * rate) | 1, 0);
				tail_keeps[i] = std::pow(10.0f, -3 * metres_there[i] / 343 / room.seconds);
			}
			// As much as the recording still had when it was cut.
			tail_loud = std::pow(10.0f, -3 * 0.24f / room.seconds);
		}
		place.add(play_back(room.recording, rate, 1, straight));
		place.add(play_back(CABIN, rate, 1, straight));
		place.add(from_around(play_back(room.recording, rate, 1, straight), rate), true);
		place.add(from_around(play_back(CABIN, rate, 1, straight), rate), true);
	}
	return true;
}

// The ground right behind the car, and then everything further away.
float RealVoice::made_up_room(float dry, float seat, float &side) {
	ground_line[ground_at] = dry;
	const float first = ground[0].pass(read(ground_line, ground_at, 0.0013f * rate), part_of(3800, rate));
	const float second = ground[1].pass(read(ground_line, ground_at, 0.0047f * rate), part_of(2200, rate));
	ground_at = (ground_at + 1) % ground_line.size();
	float sum = 0;
	std::array<float, 8> back;
	for (size_t i = 0; i < echoes.size(); i++) {
		back[i] = echoes[i].dull.pass(echoes[i].line[echoes[i].at], part_of(2600, rate));
		sum += back[i];
	}
	// Where each of them comes from, 1 is all the way to the left.
	constexpr float FROM[8] = { 0.9f, 0.7f, -0.8f, -0.9f, 0.6f, -0.7f, 0.9f, 0.8f };
	float far = 0, around = 0;
	for (size_t i = 0; i < echoes.size(); i++) {
		// Every one of them hears all others, and a part gets lost in the open.
		echoes[i].line[echoes[i].at] = dry + 0.62f * (back[i] - 0.25f * sum);
		echoes[i].at = (echoes[i].at + 1) % echoes[i].line.size();
		far += (i & 1 ? -1.0f : 1.0f) * back[i];
		around += FROM[i] * (i & 1 ? -1.0f : 1.0f) * back[i];
	}
	// The far echoes stay well below the engine. They still have the note of a moment ago, so while the
	// revs fall, louder ones beat against the new note and chop it up.
	side += (0.035f - 0.015f * seat) * 1.6f * around;
	return 0.28f * first + 0.14f * second + (0.035f - 0.015f * seat) * far;
}

float RealVoice::ring_on(float in, float &side) {
	float sum = 0, far = 0, around = 0;
	std::array<float, 8> back;
	for (size_t i = 0; i < tail.size(); i++) {
		back[i] = tail_keeps[i] * tail[i].dull.pass(tail[i].line[tail[i].at], part_of(5000, rate));
		sum += back[i];
	}
	for (size_t i = 0; i < tail.size(); i++) {
		tail[i].line[tail[i].at] = in + back[i] - 0.25f * sum;
		tail[i].at = (tail[i].at + 1) % tail[i].line.size();
		far += (i & 1 ? -1.0f : 1.0f) * back[i];
		around += (i & 2 ? -1.0f : 1.0f) * back[i];
	}
	side += tail_loud * 0.6f * around;
	return tail_loud * 0.6f * far;
}

float RealVoice::starter(const live::Sources &now) {
	const bool on = now.starter > 0;
	float hit = 0;
	if (on && !started)
		hit = 9; // The magnet throws the gear into the flywheel.
	started = on;
	// It is thrown out again at once, and its motor runs down by itself.
	const float strong = starter_on.pass(on ? 1.0f : 0.0f, part_of(on ? 12.0f : 2.2f, rate));
	if (strong < 0.002f)
		return 0;
	// Every squeeze of a cylinder holds it up, and then it works hardest and is loudest.
	const float speed = std::clamp(starter_speed.pass(on ? now.starter : 0.8f, part_of(14, rate)), 0.3f, 1.6f);
	const float work = std::clamp(1 + 2.2f * (1 - speed), 0.35f, 2.0f);
	constexpr float TEETH = 132, TURNS = 245 / 60.0f;
	tooth_at += TEETH * TURNS * speed * (0.35f + 0.65f * strong) / rate;
	if (tooth_at >= 1) {
		tooth_at -= 1;
		shaft_at = shaft_at + 1 >= 10 ? 0 : shaft_at + 1;
		// Worn teeth: none meets the next like the one before.
		tooth = 1 + 0.55f * noise();
		hit += on ? tooth : 0;
	}
	const float ring = starter_metal.ring(hit);
	// The motor whirrs, and everything rubs, once for each tooth.
	const float turn = 2 * PI * tooth_at, even = starter_tooth.pass(tooth, part_of(300, rate));
	const float whirr = even * (0.5f * std::sin(turn) + 0.32f * std::sin(2 * turn + 0.7f) + 0.2f * std::sin(3 * turn + 1.9f));
	// Its own shaft goes round once in ten teeth, a little out of true, and shakes the car with that.
	const float shaft = 2 * PI * (shaft_at + tooth_at) / 10;
	const float growl = 0.6f * std::sin(shaft) + 0.7f * std::sin(2 * shaft + 0.4f) + 0.6f * std::sin(3 * shaft + 2.1f) + 0.3f * std::sin(5 * shaft);
	const float white = noise();
	const float rub = starter_dull.pass(white - starter_rub.pass(white, part_of(350, rate)), part_of(2400, rate));
	return strong * work * top * (0.045f * growl * even + 0.045f * whirr * (1 + 0.35f * std::sin(shaft)) + 0.16f * hissing * rub * (0.6f + 0.4f * std::sin(turn)) + 0.05f * ring);
}

float RealVoice::sample(const live::Controls &asked, float *right) {
	// --- The revs hunt a little, most at idle, where nothing but luck holds them.
	const float slow = part_of(1.3f, rate);
	const float hunt = hunt_slower.pass(hunt_slow.pass(noise(), slow), slow) * std::sqrt(rate) * 0.42f;
	const float idle = gas.idle_rpm(), share = std::clamp((asked.rpm - idle) / (gas.redline_rpm() - idle), 0.0f, 1.0f);
	live::Controls wanted = asked;
	wanted.rpm *= 1 + mix.hunting * std::clamp(hunt, -2.5f, 2.5f) * (0.0015f + 0.009f * (1 - asked.gas) * (1 - share) * (1 - share));
	live::Sources now;
	gas.listen(wanted, now);
	if (light) {
		// The open end of a very short pipe can whistle at the highest note that this rate holds, which is loud enough
		// there to turn down everything else.
		now.exhaust = still_exhaust.pass(now.exhaust);
		now.intake = still_intake.pass(now.intake);
	}
	now.exhaust = quiet_exhaust.pass(now.exhaust);
	now.intake = quiet_intake.pass(now.intake);
	broken = gas.broken;
	if (turbo && beat.size() < beat.capacity()) {
		// How much harder or softer than usual the gas pushes the wheel right now.
		const float usual = driven_mean.pass(now.driven, part_of(4, rate));
		beat.push_back(beat_soft.pass(std::clamp((now.driven - usual) / (usual + 0.03f), -1.0f, 2.0f), part_of(1500, rate)));
		breath.push_back(now.drawn);
	}

	// --- Pulses. The gas they run through is torn, so parts of them come early or late. Low notes hardly
	// notice, and the higher a note is the less it stays a note.
	const float quick = part_of(420, rate);
	const float wobble = std::clamp(shake_slower.pass(shake_slow.pass(noise(), quick), quick) * std::sqrt(rate / 420) * 0.92f, -3.0f, 3.0f);
	exhaust_line[line_at] = now.exhaust;
	intake_line[line_at] = now.intake;
	const float ear = 1 / (0.16f * rate);
	const float wave = std::clamp(now.exhaust / std::sqrt(exhaust_power.of(now.exhaust, ear) + 1e-9f), -3.0f, 3.0f);
	// The loud half of a wave runs ahead of the quiet half.
	const float biting = bite * std::min(3 * share, 1.0f);
	const float ahead = mix.steep * (0.03e-3f + 0.05e-3f * now.gas + 0.06e-3f * (0.6f + 0.4f * now.gas) * biting) * rate;
	const float early = loud_wave.pass(wave, part_of(3000, rate)) * ahead;
	const float shaken = mix.shake * wobble * (0.05e-3f + 0.04e-3f * share) * rate;
	const float base = (0.0006f + 0.00018f * bite) * rate; // Long enough for the loudest wave.
	// How strong they are changes more slowly than how late they come. Anything quick in it turns strong low notes into a
	// hiss, which is all that one then hears above 1000 Hz of a quiet car.
	const float stronger = 1.25f * swells_slower.pass(swells_slow.pass(wobble, quick), quick);
	float pulses = read(exhaust_line, line_at, base - early + shaken) * (1 + mix.shake * 0.10f * stronger);
	// A silencer is a maze of holes and wool. Low notes go through as one, and high ones by many ways.
	const float smear = mix.scatter * (0.25f + 0.75f * boxed);
	// The many ways weaken some notes, and falling revs sweep through those with a woosh. An engine with bite only
	// needs them near idle, where one hears each bang.
	const float whole = 1 - std::min(bite, 1.0f) * std::clamp((share - 0.05f) / 0.15f, 0.0f, 1.0f);
	const float deep = pulse_low.pass(pulses, part_of(170, rate));
	const float rest = pulses - deep, around_in_it = silencer.pass(rest);
	pulses = deep + turned(rest, around_in_it, smear * whole);
	// At idle one hears each bang by itself, and the sharp edge of one is a click. So there all of its high notes go by
	// many ways, also in an open pipe.
	const float calm = (1 - now.gas) * std::clamp(1.2f - 4 * share, 0.0f, 1.0f);
	pulses += calm * edges.pass(turned(rest, around_in_it, 0.98f) - turned(rest, around_in_it, smear * whole), part_of(1300, rate));
	const float breath = read(intake_line, line_at, base + 1.3f * mix.shake * shake_in.pass(wobble, quick) * 0.03e-3f * rate);
	line_at = (line_at + 1) % exhaust_line.size();

	// --- The rush. It swells with every pulse, and faster gas is both louder and higher.
	const float loud = std::sqrt(exhaust_power.now) + 1e-9f;
	const float mean = speed_mean.pass(now.speed, ear);
	float swell = std::min(now.speed / (std::sqrt(speed_power.of(now.speed, ear)) + 3), 2.6f);
	// The gas in a silencer goes on whirling between two bangs. The fourth power is how strong its hiss is.
	const float whirl = part_of(9, rate);
	const float lasting = std::sqrt(std::sqrt(swell_slower.pass(swell_slow.pass(swell * swell * swell * swell, whirl), whirl)));
	swell += 0.9f * smear * (lasting - swell);
	// A turbo chops up the bangs, but as much gas still has to come out. So more of what is heard is an even rush.
	const float chopped = turbo ? std::min(2 * driven_mean.now, 1.0f) : 0;
	swell += 0.35f * chopped * (lasting - swell);
	const float rushes = hissing * rushing * mix.torn * (1 + 0.6f * chopped);
	const float white = noise();
	const float over = white - rush_low.pass(white, part_of(260, rate));
	const float tone = 1000 + 8 * std::min(now.speed, 250.0f);
	const float rush = 1.5f * rush_dark.pass(rush_high.pass(over, part_of(tone, rate)), part_of(2.5f * tone, rate));
	float rush_loud = 2.6f * rushing * mix.torn * (1 + 0.6f * chopped) * loud * (0.10f + 0.9f * std::min(mean / 120, 1.0f)) * (0.15f + 0.85f * swell * swell);
	float torn = 2.6f * rushes * loud * (0.10f + 0.9f * std::min(mean / 120, 1.0f)) * (0.15f + 0.85f * swell * swell) * rush;
	// It is a whole cloud behind the pipe, so each ear hears other parts of it.
	float torn_side = 0;
	if (right) {
		const float other = side_noise(), over_side = other - side_rush_low.pass(other, part_of(260, rate));
		const float rush_side = 1.5f * side_rush_dark.pass(side_rush_high.pass(over_side, part_of(tone, rate)), part_of(2.5f * tone, rate));
		torn_side = 0.5f * 2.6f * rushes * loud * (0.10f + 0.9f * std::min(mean / 120, 1.0f)) * (0.15f + 0.85f * swell * swell) * rush_side;
	}

	// --- Metal. It is hit as hard as the gas hits it, whatever the exhaust does. So with the pedal up
	// or behind a good silencer more of it is heard.
	float hit = block.ring(now.shared);
	for (size_t i = 0; i < own.size(); i++)
		hit += own[i].ring(gas.knock_of(int(i)));
	const float tick = ticks.ring(tick_soft.pass(now.click * (1 + 0.5f * noise()), part_of(900, rate)));
	const float strength = top * (0.10f + 0.35f * share) * (0.55f + 0.45f * now.gas) * (1 + 0.7f * wanted.seat);
	// A valve lands on its seat softly, and without any hiss around it a hard tick stands out from every engine.
	const float knocks = hit / (std::sqrt(block_power.of(hit, ear)) + 1e-12f) * metal * strength;
	const float taps = tick / (std::sqrt(tick_power.of(tick, ear)) + 1e-12f) * 0.45f * valve_noise * strength;

	// Under the bonnet it comes back from everything.
	// Belts, fan and chain run on evenly, a little louder with the revs. At idle they are much of what is heard up close.
	const float quickly = now.omega / 6 / std::max(idle, 1.0f), brush = noise();
	const float rubbing = belt_dark.pass(belt_dull.pass(brush - belt_low.pass(brush, part_of(600, rate)), part_of(900, rate)), part_of(1700, rate));
	const float uneven = std::clamp(1 + 0.25f * std::sqrt(rate / 9) * belt_slow.pass(noise(), part_of(9, rate)), 0.4f, 1.6f);
	const float running = mix.whirr * 0.21f * top * std::sqrt(rate / 48000) * uneven * std::min(quickly, 0.75f + 0.25f * quickly) * rubbing;

	// --- The noise stays behind the engine. Its loudness once came from recordings of real cars, and those have wind and
	// the hiss of a microphone in them. Without a limit it covers the high notes of an engine that has few of its own.
	// It also swells with every bang, because noise that never moves sounds like a bad recording.
	const float own_high = own_highs.pass(pulses + breath + mix.metal * (knocks + taps), part_of(2500, rate));
	const float noise_high = noise_highs.pass(torn + mix.metal * running, part_of(2500, rate));
	const float clear = std::sqrt(own_high_power.of(own_high, part_of(14, rate)));
	const float covers = std::sqrt(noise_high_power.of(noise_high, ear));
	const float most = (0.35f + 1.2f * now.gas) * clear;
	const float held = held_soft.pass(most / (most + covers + 1e-12f), part_of(200, rate));
	torn *= held, torn_side *= held, rush_loud *= held;

	const float parts = knocks + taps + held * running + starter(now);
	const float body = metal_low.pass(parts, part_of(300, rate));
	const float clatter = body + turned(parts - body, bay.pass(parts - body), 0.85f * mix.scatter);

	// --- Put together. In the seat the exhaust is behind a wall, and the engine in front.
	float behind = pulses + torn;
	if (recorded) {
		if (heard < 0)
			heard = recordings;
		heard += (recordings - heard) * part_of(8, rate);
		if (std::fabs(recordings - heard) < 1e-4f)
			heard = recordings;
		const float ringing[2] = { heard * pipe_loud[0], heard * pipe_loud[1] };
		const float rung = pipe.pass(behind, ringing);
		std::swap(behind, pipe_wait[pipe_at]);
		pipe_at = (pipe_at + 1) % pipe_wait.size();
		// The engine itself is always equally late, or two of it would weaken each other in between.
		behind = (1 - 0.12f * heard) * behind + rung;
	}
	const float muffled = seat_dull.pass(behind, part_of(480, rate));
	float dry = behind + wanted.seat * 0.75f * (muffled - behind);
	float front = breath * (1 + 0.5f * wanted.seat) + mix.metal * clatter;
	front = front_wait.pass(front, extra_late); // As far behind the exhaust as ever.
	// One stands beside the back of the car, with its nose to the right. In the seat all of that is on one line.
	const float outside = 1 - wanted.seat;
	float side = outside * (0.1f * dry - 0.35f * front) + (1 - 0.75f * wanted.seat) * torn_side;
	dry += front;

	float sound;
	if (recorded) {
		// --- The street, about as loud as it was recorded: any louder, and it chops up falling revs. In the
		// seat it is the cabin that rings.
		const float street = heard * mix.street;
		const float walls = street * walls_loud * (1 - 0.8f * wanted.seat), cabin = street * 0.45f * wanted.seat;
		const float loud_place[4] = { walls, cabin, right ? walls : 0, right ? cabin : 0 };
		side = side_wait.pass(side, extra_late);
		const float echoes = place.pass(dry, loud_place, &side);
		dry = dry_wait.pass(dry, extra_late);
		sound = dry + echoes;
		if (tail_loud > 0)
			sound += ring_on(echoes, side);
		// The recordings have no low notes. Those come back from the ground as one with the engine.
		sound += heard * ground_loud * street_ground.pass(dry, part_of(250, rate));
		// The made up echoes always listen, so that they are there when they are asked for.
		float around = 0;
		sound += (1 - heard) * mix.room * made_up_room(dry, wanted.seat, around);
		side += (1 - heard) * mix.room * around;
	} else {
		float around = 0;
		sound = dry + mix.room * made_up_room(dry, wanted.seat, around);
		side += mix.room * around;
	}

	// --- A full low end as in live_core, and more of what the ear picks out than there: beside clips of
	// thirteen real cars it was too dull above 1000 Hz.
	const float low = band_low.pass(sound, part_of(900, rate));
	sound += 0.8f * band_high.pass(sound - low, part_of(6500, rate));
	sound += 0.7f * rumble.pass(sound, part_of(180, rate));
	const float keep = 1 / (1 + 2 * PI * 32 / rate);
	dc1 = keep * (dc1 + sound - last_in);
	last_in = sound;
	dc2 = keep * (dc2 + dc1 - last_mid);
	last_mid = dc1;

	// --- Loudness. More of the difference between idle and full gas stays than in live_core, and the
	// peaks have room, because a bang that is cut flat is a buzz.
	const float pass = 1 / (1 + 2 * PI * 350 / rate);
	ear_high = pass * (ear_high + dc2 - ear_last);
	ear_last = dc2;
	loudest = std::sqrt(out_power.of(ear_high, 1 / (0.22f * rate))) + 1e-9f;
	const float even = 0.105f / top * std::pow(top / std::max(loudest, top * 0.004f), 0.5f);
	fade = std::min(fade + 1 / (0.15f * rate), 1.0f);
	if (light && air.size() < air.capacity())
		air.push_back({ rush_loud * (1 - 0.75f * wanted.seat) * even * fade, tone });
	if (!right)
		return std::tanh(dc2 * even) * fade;

	// --- The two ears. Low notes go round a head, so they are the same in both. The rest gets the same tone as
	// the middle.
	side *= mix.wide;
	side -= side_low.pass(side, part_of(220, rate));
	side -= side_lower.pass(side, part_of(220, rate));
	side += 0.8f * side_band_high.pass(side - side_band_low.pass(side, part_of(900, rate)), part_of(6500, rate));
	*right = std::tanh((dc2 - side) * even) * fade;
	return std::tanh((dc2 + side) * even) * fade;
}

void RealVoice::play(const live::Controls &wanted, float *out, int count, float *right) {
	for (int i = 0; i < count; i++) {
		float other = 0;
		out[i] = broken ? 0.0f : sample(wanted, right ? &other : nullptr);
		if (!std::isfinite(out[i]) || !std::isfinite(other)) {
			broken = true;
			out[i] = other = 0;
		}
		if (right)
			right[i] = other;
	}
}

bool calibrate_real(EngineSpec &spec, bool quick) {
	const int RATE = quick ? 24000 : 48000;
	double most = 0;
	EngineSpec test = spec;
	test.voice.pops = 0;
	// The metal is set by the top itself, so it takes a second round to settle.
	for (int round = 0; round < 2; round++) {
		test.voice.real_top = most > 0 ? most : 1e-6;
		most = 0;
		constexpr double PARTS[3] = { 0.35, 0.65, 0.95 };
		double loud[3] = {};
		parallel_for(3, [&](int i) {
			RealVoice voice;
			if (!voice.load(test, float(RATE)))
				return;
			live::Controls wanted;
			wanted.rpm = float(spec.idle_rpm + (spec.redline_rpm - spec.idle_rpm) * PARTS[i]);
			wanted.gas = 1;
			wanted.has_sim = true;
			wanted.boost_bar = float(spec.turbo.boost_bar);
			std::vector<float> sound(size_t(RATE * (quick ? 7 : 12) / 10));
			voice.play(wanted, sound.data(), int(sound.size()));
			if (!voice.broken)
				loud[i] = voice.loudest;
		});
		for (double each : loud) {
			if (!(each > 0))
				return false;
			most = std::max(most, each);
		}
	}
	spec.voice.real_top = quick ? 1.6 * most : most; // A short and dull listen misses that much.
	return most > 0;
}

} // namespace ngen
