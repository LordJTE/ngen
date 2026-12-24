#include "real_voice.hpp"

#include <algorithm>
#include <cmath>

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

// From one sound to another that is as loud but has nothing to do with it, without a dip on the way.
static float turned(float from, float to, float share) {
	return std::sqrt(std::max(1 - share * share, 0.0f)) * from + share * to;
}

float RealVoice::noise() {
	luck ^= luck << 13;
	luck ^= luck >> 7;
	luck ^= luck << 17;
	return float(int32_t(luck >> 32)) * (1.0f / 2147483648.0f);
}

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
	const float kept_recordings = recordings;
	*this = RealVoice();
	mix = kept;
	recorded = kept_recorded;
	recordings = kept_recordings;
	rate = new_rate;
	if (!gas.load(make_real_recipe(spec), rate))
		return false;
	top = spec.voice.real_top > 0 ? float(spec.voice.real_top) : 1;
	const float parts = std::sqrt(float(spec.voice.rattle));
	metal = float(spec.voice.metal) * parts;
	valve_noise = float(spec.voice.valve_noise) * parts;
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
	bells(ticks, 48, 1100, 9000, 0.04f, 0.3f);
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
	silencer.make(rate, 1.3f);
	bay.make(rate, 1);

	if (recorded) {
		// A wide pipe rings lower than a narrow one, and a silencer hides most of its ringing.
		const float fast = std::clamp(std::sqrt(30 / std::max(cm2, 1.0f)), 0.6f, 1.6f);
		pipe.add(play_back(PIPE_OPEN, rate, fast, 0));
		pipe.add(play_back(PIPE_BOXED, rate, fast, 0));
		pipe_loud[0] = mix.pipe * (0.45f - 0.28f * boxed);
		pipe_loud[1] = mix.pipe * 0.32f * boxed;
		// What came straight at the microphone is the engine itself, so that is left out.
		const size_t straight = size_t(0.0015f * rate) + Convolver::LATE;
		place.add(play_back(STREET, rate, 1, straight));
		place.add(play_back(CABIN, rate, 1, straight));
	}
	return true;
}

// The ground right behind the car, and then everything further away.
float RealVoice::made_up_room(float dry, float seat) {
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
	float far = 0;
	for (size_t i = 0; i < echoes.size(); i++) {
		// Every one of them hears all others, and a part gets lost in the open.
		echoes[i].line[echoes[i].at] = dry + 0.62f * (back[i] - 0.25f * sum);
		echoes[i].at = (echoes[i].at + 1) % echoes[i].line.size();
		far += (i & 1 ? -1.0f : 1.0f) * back[i];
	}
	// The far echoes stay well below the engine. They still have the note of a moment ago, so while the
	// revs fall, louder ones beat against the new note and chop it up.
	return 0.28f * first + 0.14f * second + (0.035f - 0.015f * seat) * far;
}

float RealVoice::sample(const live::Controls &asked) {
	// --- The revs hunt a little, most at idle, where nothing but luck holds them.
	const float slow = part_of(1.3f, rate);
	const float hunt = hunt_slower.pass(hunt_slow.pass(noise(), slow), slow) * std::sqrt(rate) * 0.42f;
	const float idle = gas.idle_rpm(), share = std::clamp((asked.rpm - idle) / (gas.redline_rpm() - idle), 0.0f, 1.0f);
	live::Controls wanted = asked;
	wanted.rpm *= 1 + mix.hunting * std::clamp(hunt, -2.5f, 2.5f) * (0.0015f + 0.009f * (1 - asked.gas) * (1 - share) * (1 - share));
	live::Sources now;
	gas.listen(wanted, now);
	broken = gas.broken;

	// --- Pulses. The gas they run through is torn, so parts of them come early or late. Low notes hardly
	// notice, and the higher a note is the less it stays a note.
	const float quick = part_of(420, rate);
	const float wobble = std::clamp(shake_slower.pass(shake_slow.pass(noise(), quick), quick) * std::sqrt(rate / 420) * 0.92f, -3.0f, 3.0f);
	exhaust_line[line_at] = now.exhaust;
	intake_line[line_at] = now.intake;
	const float ear = 1 / (0.16f * rate);
	const float wave = std::clamp(now.exhaust / std::sqrt(exhaust_power.of(now.exhaust, ear) + 1e-9f), -3.0f, 3.0f);
	// The loud half of a wave runs ahead of the quiet half.
	const float ahead = mix.steep * (0.03e-3f + 0.05e-3f * now.gas) * rate;
	const float early = loud_wave.pass(wave, part_of(3000, rate)) * ahead;
	const float shaken = mix.shake * wobble * (0.05e-3f + 0.04e-3f * share) * rate;
	const float base = 0.0006f * rate;
	float pulses = read(exhaust_line, line_at, base - early + shaken) * (1 + mix.shake * 0.10f * wobble);
	// A silencer is a maze of holes and wool. Low notes go through as one, and high ones by many ways.
	const float smear = mix.scatter * (0.25f + 0.75f * boxed);
	const float deep = pulse_low.pass(pulses, part_of(300, rate));
	pulses = deep + turned(pulses - deep, silencer.pass(pulses - deep), smear);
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
	const float white = noise();
	const float over = white - rush_low.pass(white, part_of(260, rate));
	const float tone = 1000 + 8 * std::min(now.speed, 250.0f);
	const float rush = 1.5f * rush_dark.pass(rush_high.pass(over, part_of(tone, rate)), part_of(2.5f * tone, rate));
	const float torn = 2.6f * mix.torn * loud * (0.10f + 0.9f * std::min(mean / 120, 1.0f)) * (0.15f + 0.85f * swell * swell) * rush;

	// --- Metal. It is hit as hard as the gas hits it, whatever the exhaust does. So with the pedal up
	// or behind a good silencer more of it is heard.
	float hit = block.ring(now.shared);
	for (size_t i = 0; i < own.size(); i++)
		hit += own[i].ring(gas.knock_of(int(i)));
	const float tick = ticks.ring(now.click * (1 + 0.5f * noise()));
	const float strength = top * (0.10f + 0.35f * share) * (0.55f + 0.45f * now.gas) * (1 + 0.7f * wanted.seat);
	const float knocks = hit / (std::sqrt(block_power.of(hit, ear)) + 1e-12f) * metal * strength;
	const float taps = tick / (std::sqrt(tick_power.of(tick, ear)) + 1e-12f) * valve_noise * strength;

	// Under the bonnet it comes back from everything.
	const float body = metal_low.pass(knocks + taps, part_of(300, rate));
	const float clatter = body + turned(knocks + taps - body, bay.pass(knocks + taps - body), 0.85f * mix.scatter);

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
	dry += breath * (1 + 0.5f * wanted.seat) + mix.metal * clatter;
	dry += now.starter * top * 0.05f;

	float sound;
	if (recorded) {
		// --- The street, about as loud as it was recorded: any louder, and it chops up falling revs. In the
		// seat it is the cabin that rings.
		const float street = heard * mix.street;
		const float loud_place[2] = { street * 1.2f * (1 - 0.8f * wanted.seat), street * 0.45f * wanted.seat };
		sound = dry + place.pass(dry, loud_place);
		// The recordings have no low notes. Those come back from the ground as one with the engine.
		sound += heard * 0.35f * street_ground.pass(dry, part_of(250, rate));
		// The made up echoes always listen, so that they are there when they are asked for.
		sound += (1 - heard) * mix.room * made_up_room(dry, wanted.seat);
	} else {
		sound = dry + mix.room * made_up_room(dry, wanted.seat);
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
	return std::tanh(dc2 * even) * fade;
}

void RealVoice::play(const live::Controls &wanted, float *out, int count) {
	for (int i = 0; i < count; i++) {
		out[i] = broken ? 0.0f : sample(wanted);
		if (!std::isfinite(out[i])) {
			broken = true;
			out[i] = 0;
		}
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
		for (double part : { 0.35, 0.65, 0.95 }) {
			RealVoice voice;
			if (!voice.load(test, float(RATE)))
				return false;
			live::Controls wanted;
			wanted.rpm = float(spec.idle_rpm + (spec.redline_rpm - spec.idle_rpm) * part);
			wanted.gas = 1;
			wanted.has_sim = true;
			wanted.boost_bar = float(spec.turbo.boost_bar);
			std::vector<float> sound(size_t(RATE * (quick ? 7 : 12) / 10));
			voice.play(wanted, sound.data(), int(sound.size()));
			if (voice.broken)
				return false;
			most = std::max(most, double(voice.loudest));
		}
	}
	spec.voice.real_top = quick ? 1.6 * most : most; // A short and dull listen misses that much.
	return most > 0;
}

} // namespace ngen
