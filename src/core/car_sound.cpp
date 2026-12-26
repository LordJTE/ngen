#include "car_sound.hpp"

#include <algorithm>
#include <cmath>
#include <utility>

namespace ngen {

static constexpr float PI = 3.14159265f, FINAL_DRIVE = 3.9f;

static float part_of(float tone, float rate) {
	return 1 - std::exp(-2 * PI * tone / rate);
}

CarState car_state_from(const Powertrain &train, float speed, float slip, float seat) {
	const DriveSpec &drive = train.gearbox.drive;
	CarState s;
	s.speed = std::fabs(speed);
	s.wheel_turns = s.speed / (2 * PI * float(drive.wheel_radius_m));
	s.place = train.gearbox.place();
	// Also between two gears, where the box says 0 for a moment.
	const size_t gear = size_t(std::max(s.place - 1, 0));
	s.ratio = s.place < 0 ? float(drive.reverse_ratio) : s.place > 0 && gear < drive.ratios.size() ? float(drive.ratios[gear]) : 0.0f;
	s.pull = s.ratio > 0 ? float(train.wheel_nm / (drive.clutch_nm * double(s.ratio))) * (s.place < 0 ? -1.0f : 1.0f) : 0.0f;
	s.slip = slip;
	s.seat = seat;
	s.racing = drive.straight_gears || drive.max_rpm > 11000;
	return s;
}

float CarSound::noise() {
	luck ^= luck << 13;
	luck ^= luck >> 7;
	luck ^= luck << 17;
	return float(int32_t(luck >> 32)) * (1.0f / 2147483648.0f);
}

float CarSound::Ring::pass(float in, float hz, float seconds, float rate) {
	const float keep = std::exp(-1 / (seconds * rate)), turn = 2 * PI * hz / rate;
	const float now = 2 * keep * std::cos(turn) * a - keep * keep * b + std::sin(turn) * in;
	b = a, a = now;
	return now;
}

float CarSound::road(Ear &ear, float rate, float squeal_hz) {
	// Every noise is as loud at every rate.
	const float white = noise() * std::sqrt(rate / 48000), other = noise() * std::sqrt(rate / 48000);
	// Above 110 km/h it grows slower, or nothing else would be heard in a race car.
	const float fast = std::min(speed / 30, 0.5f + speed / 60), rolls = fast * std::sqrt(fast);

	// --- The tread on the stones. Outside it is a hiss around 900 Hz. In the car most of that stays out, and
	// what comes through the wheels is the drumming below 200 Hz.
	const float tone = 700 + 500 * std::min(fast, 1.5f);
	const float hiss = ear.road_high.pass(white - ear.road_low.pass(white, part_of(450, rate)), part_of(tone, rate));
	const float drum = ear.deep_high.pass(other - ear.deep_low.pass(other, part_of(45, rate)), part_of(150, rate));
	float sound = tyres_now * rolls * ((0.25f - 0.16f * seat) * hiss + (0.13f + 0.55f * seat) * drum);

	// --- The wind. Its noise grows with a high power of the speed, and it never blows evenly.
	if (wind_now > 0) {
		const float gust = 1 + std::clamp(ear.gust.pass(noise(), part_of(1.5f, rate)) * std::sqrt(rate / 1.5f) * 0.45f, -0.6f, 0.9f);
		const float air = ear.wind_high.pass(other - ear.wind_low.pass(other, part_of(160, rate)), part_of(350 + 350 * fast, rate));
		sound += wind_now * fast * fast * std::min(fast, 1.6f) * gust * (0.16f + 0.05f * seat) * ear.wind_top.pass(air, part_of(1800, rate));
	}

	// --- Tyres that slide hold on and let go some hundred times a second, never quite evenly.
	const float slides = std::clamp((slip - 0.92f) / 0.35f, 0.0f, 1.0f);
	if (slides > 0 && tyres_now > 0) {
		const float moves = std::min(1.0f, 0.25f + speed / 8);
		ear.wander += (noise() * std::sqrt(rate / 14) - ear.wander) * part_of(14, rate);
		const float hz = squeal_hz * (1 + 0.05f * std::clamp(ear.wander, -2.5f, 2.5f)) * (1.1f - 0.2f * slides);
		ear.squeal += hz / rate;
		ear.squeal -= std::floor(ear.squeal);
		const float turn = 2 * PI * ear.squeal, rough = 1 + 0.5f * std::clamp(ear.wander, -1.5f, 1.5f);
		const float cry = std::sin(turn + 0.8f * std::sin(turn)) + 0.35f * std::sin(2 * turn + 1.1f) + 0.12f * std::sin(3 * turn);
		const float skid = ear.skid_high.pass(white - ear.skid_low.pass(white, part_of(500, rate)), part_of(1500, rate));
		sound += tyres_now * slides * moves * (1 - 0.6f * seat) * (0.028f * rough * cry + 0.22f * skid);
	}
	return sound;
}

void CarSound::add(const CarState &wanted, float rate, float *out, int count, float *right) {
	if (!started) {
		started = true;
		place = wanted.place;
		speed = wanted.speed, turns = wanted.wheel_turns, seat = wanted.seat;
	}
	if (wanted.place != place) {
		// Out of the one gear, and a moment later into the other. Then everything has to turn as fast as the wheels.
		const float hard = std::min(0.45f + 0.03f * wanted.wheel_turns + 0.35f * std::fabs(pull), 1.2f);
		hit = 0.35f * hard;
		if (wanted.place != 0) {
			second_hit = hard * (1 + 0.25f * noise());
			second_in = 0.085f * rate;
		}
		place = wanted.place;
		last_way = 0;
		rest = 0.3f * rate;
	}
	// The teeth have some play. When the engine starts to pull or to brake, it is taken up with a clunk.
	const int way = wanted.pull > 0.05f ? 1 : wanted.pull < -0.03f ? -1 : 0;
	if (way && last_way && way != last_way && rest <= 0) {
		hit = std::max(hit, 0.22f);
		rest = 0.25f * rate;
	}
	if (way)
		last_way = way;
	bool silent = true;
	for (const auto &[wish, now] : { std::pair<float, float *>{ tyres, &tyres_now }, { gears, &gears_now }, { wind, &wind_now } }) {
		if (wish <= 0 && *now < 1e-4f)
			*now = 0;
		silent = silent && wish <= 0 && *now <= 0;
	}
	if (silent) {
		speed = wanted.speed, turns = wanted.wheel_turns, seat = wanted.seat;
		hit = 0, second_in = -1;
		return;
	}

	const float quick = part_of(12, rate), quicker = part_of(25, rate);
	const float grips = part_of(2.5f, rate); // A tyre needs a moment before it slides.
	// The teeth of a pair of gears always add up to about 60. The box turns the shaft to the axle.
	const float box = std::max(wanted.ratio / FINAL_DRIVE, 0.3f), teeth = std::round(60 * box / (1 + box));
	for (int i = 0; i < count; i++) {
		speed += (wanted.speed - speed) * quick;
		turns += (wanted.wheel_turns - turns) * quick;
		pull += (wanted.pull - pull) * quicker;
		slip += (std::min(wanted.slip, 1.6f) - slip) * grips;
		seat += (wanted.seat - seat) * quick;
		tyres_now += (tyres - tyres_now) * quick;
		gears_now += (gears - gears_now) * quick;
		wind_now += (wind - wind_now) * quick;
		mesh += ((wanted.ratio > 0 ? 1.0f : 0.0f) - mesh) * quicker;

		// --- Teeth. Each one that takes over from the last bends a little, so it sings louder the harder it works.
		// Slanted ones of a road car are nearly silent. Straight ones, as in reverse and in a race car, howl.
		const float shaft = turns * FINAL_DRIVE;
		const float axle_hz = turns * 41, gear_hz = shaft * teeth;
		const auto go = [&](float &at, float hz) { at += std::min(hz / rate, 0.45f), at -= std::floor(at); };
		go(axle_at, axle_hz), go(gear_at, gear_hz), go(shaft_at, shaft);
		const float works = 0.25f + std::sqrt(std::min(std::fabs(pull), 1.5f));
		const auto heard = [](float hz) { return std::min(hz / 500, 1.0f) / (1 + (hz / 3500) * (hz / 3500)); };
		const float out_of_true = 1 + 0.25f * std::sin(2 * PI * shaft_at);
		const float straight = place < 0 ? 3.0f : wanted.racing ? 3.5f : 1.0f;
		const float g = 2 * PI * gear_at, a = 2 * PI * axle_at;
		const float whine = works * out_of_true * (0.007f * straight * mesh * heard(gear_hz) * (std::sin(g) + 0.3f * std::sin(2 * g + 0.6f)) + 0.006f * heard(axle_hz) * (std::sin(a) + 0.35f * std::sin(2 * a + 1.3f)));

		// --- Thuds, in the housing and the floor.
		if (second_in >= 0 && --second_in < 0)
			hit = second_hit;
		if (hit > 0)
			hit_loud = hit, hit = 0;
		rest -= rest > 0 ? 1.0f : 0.0f;
		float thud = 0;
		if (hit_loud > 1e-4f || std::fabs(metal[0].a) > 1e-6f) {
			// The blow itself takes some thousandths of a second.
			hit_loud *= std::exp(-1 / (0.0025f * rate));
			const float blow = hit_loud * (0.6f + 0.4f * noise()) * 48000 / rate;
			constexpr float HZ[6] = { 68, 117, 203, 410, 870, 1530 }, S[6] = { 0.045f, 0.035f, 0.026f, 0.016f, 0.010f, 0.006f }, L[6] = { 1, 0.8f, 0.6f, 0.45f, 0.3f, 0.18f };
			for (size_t m = 0; m < metal.size(); m++)
				thud += L[m] * metal[m].pass(blow, HZ[m], S[m], rate);
		}
		const float box_sound = gears_now * ((0.5f + 0.9f * seat) * whine + (0.0017f + 0.0022f * seat) * thud);

		// --- One pair of wheels for each ear. The gearbox is at the engine, see RealVoice::sample().
		const float one = road(ears[0], rate, 690), two = road(ears[1], rate, 795);
		if (right) {
			const float aside = 0.2f * (1 - seat);
			out[i] = std::clamp(out[i] + 0.8f * one + 0.2f * two + (1 - aside) * box_sound, -1.0f, 1.0f);
			right[i] = std::clamp(right[i] + 0.8f * two + 0.2f * one + (1 + aside) * box_sound, -1.0f, 1.0f);
		} else {
			out[i] = std::clamp(out[i] + 0.5f * (one + two) + box_sound, -1.0f, 1.0f);
		}
	}
}

} // namespace ngen
