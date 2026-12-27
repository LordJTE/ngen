// Many cars around a player: which of them are live, and what that costs. Through the shared library, as in a game.
#include <cmath>
#include <cstdio>
#include <memory>
#include <vector>

#include "ngen/engine_sim.h"
#include "ngen/nearby.hpp"

static int failed = 0;

static void check(bool fine, const char *what) {
	std::printf("%s  %s\n", fine ? "ok   " : "WRONG", what);
	failed += !fine;
}

struct Street {
	ngen::NearbyCars all;
	std::vector<std::unique_ptr<ngen::NearbyCar>> cars;
	uint64_t moment = 0;
	ngen::NearbyCar &park(float distance, ngen::LiveSound live = ngen::LiveSound::Nearby) {
		cars.push_back(std::make_unique<ngen::NearbyCar>());
		cars.back()->distance = distance, cars.back()->live = live;
		all.add(cars.back().get());
		return *cars.back();
	}
	void go(float seconds) {
		for (int i = 0; i < int(std::lround(seconds * 60)); i++) {
			moment++;
			for (auto &car : cars) {
				all.choose(moment);
				car->fade(1 / 60.0f);
			}
		}
	}
	int live() const {
		int count = 0;
		for (auto &car : cars)
			count += car->live_loudness() > 0.99f;
		return count;
	}
};

static void choosing() {
	Street street;
	ngen::NearbyCar &own = street.park(500, ngen::LiveSound::Always);
	for (int i = 0; i < 50; i++)
		street.park(5.0f + 5 * float(i));
	street.park(1, ngen::LiveSound::Never);
	street.go(1 / 60.0f);
	check(street.live() == 3 && own.live_loudness() == 1 && street.cars[1]->live_loudness() == 1 && street.cars[2]->live_loudness() == 1, "the player's car and the two nearest, at once");
	check(street.cars.back()->live_loudness() == 0 && !street.cars.back()->plays(), "never means never");
	street.cars[1]->distance = 80;
	street.go(0.25f);
	const float leaves = street.cars[1]->live_loudness(), loops = street.cars[1]->loops_loudness();
	check(leaves > 0.5f && leaves < 0.9f && std::fabs(leaves * leaves + loops * loops - 1) < 1e-4f, "one that leaves fades over into its loops");
	street.go(0.5f);
	check(street.cars[1]->live_loudness() == 0 && street.cars[1]->plays(), "it plays on for a moment, so that the engine notices");
	street.go(0.5f);
	check(!street.cars[1]->plays() && street.live() == 3 && street.cars[3]->live_loudness() == 1, "and then the next one has its place");

	// Two side by side don't take turns.
	int changes = 0;
	for (int i = 0; i < 200; i++) {
		const float before = street.cars[4]->live_loudness();
		street.cars[3]->distance = 15 + 0.5f * std::sin(float(i)), street.cars[4]->distance = 15 - 0.5f * std::sin(float(i));
		street.go(1 / 60.0f);
		changes += before != street.cars[4]->live_loudness();
	}
	check(changes == 0, "cars side by side don't take turns");
	own.live = ngen::LiveSound::Nearby;
	street.cars[10]->live = ngen::LiveSound::Always;
	street.go(1);
	check(own.live_loudness() == 0 && street.cars[10]->live_loudness() == 1 && street.live() == 3, "the player can change cars");
	street.all.most = 0;
	street.go(1);
	check(street.live() == 1, "the player's own is live even when no other may be");
	for (auto &car : street.cars)
		street.all.remove(car.get());
	check(street.all.empty(), "all can leave");
}

constexpr int RATE = 48000, BLOCK = RATE / 100;

struct Car {
	esim_handle_t *sim = esim_create(float(RATE));
	esim_controls_t c{};
	std::vector<float> sound;
	explicit Car(const char *preset) {
		c.ignition_on = c.automatic = 1, c.condition = 1;
		c.gear = 1;
		esim_set_sound(sim, ESIM_SOUND_REALISTIC);
		esim_load_preset(sim, preset);
	}
	~Car() { esim_destroy(sim); }
	// Returns the loudest sample.
	float go(float seconds, bool render = true) {
		float block[BLOCK], most = 0;
		for (int i = 0; i < int(std::lround(seconds * 100)); i++) {
			esim_set_controls(sim, &c);
			esim_step_physics(sim, 0.01f);
			if (!render)
				continue;
			esim_render_audio(sim, block, BLOCK);
			for (float x : block)
				most = std::fmax(most, std::isfinite(x) ? std::fabs(x) : 99), sound.push_back(x);
		}
		return most;
	}
	// How strong its last sound is, in that many seconds.
	float level(float seconds) const {
		double sum = 0;
		const size_t count = size_t(seconds * float(RATE));
		for (size_t i = sound.size() - count; i < sound.size(); i++)
			sum += double(sound[i]) * sound[i];
		return float(std::sqrt(sum / double(count)));
	}
	esim_telemetry_t now() const {
		esim_telemetry_t t;
		esim_get_telemetry(sim, &t);
		return t;
	}
};

static void sleeping(const char *preset) {
	std::printf("       %s\n", preset);
	Car always(preset), sleeper(preset);
	const auto both = [&](float seconds, float gas, float speed, bool render) {
		for (Car *car : { &always, &sleeper })
			car->c.throttle = gas, car->c.car_speed_mps = speed;
		always.go(seconds);
		return sleeper.go(seconds, render);
	};
	both(1, 0.3f, 10, true);
	check(always.sound == sleeper.sound, "both sound the same at first");
	esim_set_heard(sleeper.sim, 0);
	both(0.3f, 0.3f, 10, true);
	check(both(0.5f, 1, 15, true) == 0, "not heard, it is silent");
	both(3, 1, 35, false);
	both(0.5f, 0, 35, false); // Lets the air out of its turbo while it sleeps.
	both(0.5f, 0.6f, 30, false);
	check(always.now().rpm == sleeper.now().rpm && always.now().wheel_torque_nm == sleeper.now().wheel_torque_nm, "it drives the same all along");
	esim_set_heard(sleeper.sim, 1);
	const float first = both(0.05f, 0.6f, 30, true);
	both(0.15f, 0.6f, 30, true);
	both(0.5f, 0.6f, 30, true);
	const float level = sleeper.level(0.5f) / always.level(0.5f), usual = always.go(0.5f);
	std::printf("       awake again: %.2f times as loud as one that never slept, first peak %.2f of %.2f\n", level, first, usual);
	check(level > 0.8f && level < 1.25f && first < 1.3f * usual, "it wakes up without a bang, and as loud as it should be");

	Car far(preset);
	esim_set_heard(far.sim, 0);
	check(far.go(0.5f) == 0, "one that starts far away is silent from the first sample");
	esim_set_sound(far.sim, ESIM_SOUND_RECORDED);
	esim_load_preset(far.sim, "nissan_primera");
	check(far.go(0.5f) == 0, "also when its engine changes");
	esim_set_heard(far.sim, 1);
	far.go(0.3f);
	check(far.level(0.2f) > 0.01f && far.now().cylinder_count == 4 && !far.now().broken, "and then the new one is heard");
}

int main() {
	choosing();
	sleeping("mitsubishi_lancer_evo");
	sleeping("red_bull_rb1");
	sleeping("mercedes_c180_kompressor");
	std::printf(failed ? "%d failed\n" : "all fine\n", failed);
	return failed != 0;
}
