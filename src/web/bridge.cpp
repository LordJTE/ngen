// Between the web page and the engine. A worker of the page calls these, always from one thread.
//
// ngen_step() moves everything on by 1/120 s: the driver, the engine, a simple car, and the sound of it.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include <emscripten/emscripten.h>
#include <nlohmann/json.hpp>

#include "core/cfd_dyno.hpp"
#include "core/drivetrain.hpp"
#include "core/live_core.h"
#include "core/real_voice.hpp"
#include "core/sound_feed.hpp"
#include "core/topology.hpp"

using nlohmann::json;

namespace {

constexpr double AIR_DRAG = 0.42, ROLLING = 0.013, GRAVITY = 9.81;

enum class Sound { Gunkride, Real, Recorded };

// The same engine in one of its sounds.
struct Voice {
	std::unique_ptr<live::Engine> old;
	std::unique_ptr<ngen::RealVoice> real;

	bool load(const ngen::EngineSpec &spec, float rate, Sound which) {
		if (which == Sound::Gunkride) {
			old = std::make_unique<live::Engine>();
			return old->load(ngen::make_recipe(spec), rate);
		}
		real = std::make_unique<ngen::RealVoice>();
		real->recorded = which == Sound::Recorded;
		ngen::EngineSpec heard = spec;
		return (heard.voice.real_top > 0 || ngen::calibrate_real(heard)) && real->load(heard, rate);
	}
	void towards(live::Controls &now, const live::Controls &wanted, float *out, int count, float &loud) {
		if (real)
			ngen::play_towards(*real, now, wanted, out, count, loud);
		else
			ngen::play_towards(*old, now, wanted, out, count, loud);
	}
	bool broken() const { return real ? real->broken : old->broken; }
	const live::Engine &gas() const { return real ? real->gas : *old; }
};

struct World {
	int rate = 48000;
	ngen::EngineSpec spec;
	ngen::Powertrain train;
	std::unique_ptr<Voice> sound;
	Sound which = Sound::Gunkride;
	live::Controls now;
	float loud = 1;
	// The one before a change of its parts, which fades out under the new one.
	std::unique_ptr<Voice> leaving;
	live::Controls leaving_now;
	float leaving_loud = 1, leaving_part = 0;
	live::TelemetrySnapshot gas;
	ngen::DriverInput driver;
	ngen::TorqueMode mode = ngen::TorqueMode::Cfd;
	bool key = true, starter = false, antilag = true;
	float seat = 0;
	double speed = 0, mass = 1300, grip = 1; // Of the car, metres per second and kilograms.
	double left = 0; // Samples that didn't fit in the last step.
};

World world;
std::string answer;
std::vector<float> samples, shown;

const char *say(std::string text) {
	answer = std::move(text);
	return answer.c_str();
}

template <class Work>
const char *safely(Work work) {
	try {
		return say(work());
	} catch (const std::exception &e) {
		return say(json{ { "error", e.what() } }.dump());
	}
}

ngen::EngineSpec read(const char *text) {
	ngen::EngineSpec spec;
	std::string why;
	if (!ngen::from_json(text, spec, why))
		throw std::runtime_error(why);
	return spec;
}

json curve_json(const ngen::CfdCurve &curve) {
	json points = json::array();
	for (const ngen::CfdPoint &p : curve.points)
		points.push_back({ p.rpm, p.open_nm, p.boosted_nm, p.closed_nm, p.friction_nm, p.filling, p.boosted_filling, p.peak_bar });
	return { { "boost", curve.boost_bar }, { "points", points } };
}

ngen::CfdCurve curve_from(const json &from) {
	ngen::CfdCurve curve;
	curve.boost_bar = from.at("boost");
	for (const json &p : from.at("points"))
		curve.points.push_back({ p.at(0), p.at(1), p.at(2), p.at(3), p.at(4), p.at(5), p.at(6), p.at(7) });
	return curve;
}

void start_sound(bool blend = false, Sound which = world.which) {
	auto fresh = std::make_unique<Voice>();
	if (!fresh->load(world.spec, float(world.rate), which))
		throw std::runtime_error("the live engine refuses this one");
	if (blend && world.sound) {
		world.leaving = std::move(world.sound);
		world.leaving_now = world.now;
		world.leaving_loud = world.loud;
		world.leaving_part = 1;
	} else {
		world.leaving.reset();
	}
	world.sound = std::move(fresh);
	world.gas.reserve();
	world.now = ngen::controls_from(world.train.engine, world.seat);
}

// What the page draws: torque and power at full gas, held at each speed.
json dyno() {
	json points = json::array();
	for (const ngen::DynoPoint &p : ngen::DynoBench(world.train.engine).constant_rpm())
		points.push_back({ p.rpm, p.torque_nm, p.power_hp });
	return points;
}

// Only as much of a car as the engine has to feel.
void roll(double delta) {
	const double radius = world.train.gearbox.drive.wheel_radius_m;
	const double most = world.grip * world.mass * GRAVITY;
	const double push = std::clamp(world.train.wheel_nm / radius, -most, most);
	const double way = world.speed > 0 ? 1 : world.speed < 0 ? -1 : 0;
	const double against = AIR_DRAG * world.speed * world.speed * way;
	const double before = world.speed;
	world.speed += (push - against) / world.mass * delta;
	// Brakes and tyres stop it, but never push it back.
	const double hold = (ROLLING + (world.driver.handbrake ? 0.6 : 0.0) + world.driver.brake * 1.0) * GRAVITY * delta;
	if (std::fabs(world.speed) <= hold && (before == 0 || std::fabs(push) < hold / delta * world.mass))
		world.speed = 0;
	else
		world.speed -= std::copysign(std::min(hold, std::fabs(world.speed)), world.speed);
}

} // namespace

extern "C" {

EMSCRIPTEN_KEEPALIVE const char *ngen_presets() {
	return safely([] {
		json all = json::array();
		for (const std::string &name : ngen::preset_names()) {
			ngen::EngineSpec spec;
			ngen::find_preset(name, spec);
			all.push_back(json::parse(ngen::to_json(spec)));
		}
		return all.dump();
	});
}

// The curve is what the dyno measured, or empty: then it drives with Gunkride's until there is one.
// With keep it is the same engine with other parts, which goes on as fast and as hot as it was.
EMSCRIPTEN_KEEPALIVE const char *ngen_load(const char *spec, const char *curve, int rate, double mass, int keep) {
	return safely([&] {
		const ngen::EngineSpec wanted = read(spec);
		const ngen::EngineSpec before = world.spec;
		world.rate = rate;
		world.spec = wanted;
		const ngen::Powertrain old = world.train;
		world.train = ngen::Powertrain(wanted);
		world.train.set_mode(world.mode);
		if (*curve)
			world.train.engine.set_curve(curve_from(json::parse(curve)));
		world.mass = mass;
		world.grip = std::clamp(1300 / mass, 0.6, 1.4);
		if (keep) {
			ngen::CarEngine &e = world.train.engine;
			const ngen::CarEngine &was = old.engine;
			e.omega_rad_s = was.omega_rad_s;
			e.stalled = was.stalled, e.cranking = was.cranking, e.manifold_kpa = was.manifold_kpa;
			e.coolant_c = was.coolant_c, e.oil_c = was.oil_c, e.exhaust_c = was.exhaust_c, e.intercooler = was.intercooler;
			e.turbo.spin = was.turbo.spin, e.turbo.pressure = was.turbo.pressure, e.turbo.boost_bar = was.turbo.boost_bar;
			world.train.gearbox = old.gearbox;
			world.train.gearbox.drive = e.drive;
			world.train.clutch = old.clutch;
		} else {
			world.speed = world.left = 0;
		}
		try {
			start_sound(keep);
		} catch (...) {
			world.spec = before;
			world.train = old;
			throw;
		}
		const ngen::DriveSpec &d = world.train.engine.drive;
		return json{ { "idle", d.idle_rpm }, { "redline", d.max_rpm }, { "gears", d.ratios.size() }, { "turbo", world.spec.turbo.boost_bar > 0 },
			{ "cylinders", world.spec.cylinders() }, { "litres", world.spec.litres() }, { "knock", 1 - ngen::knock_share(wanted, wanted.redline_rpm * 0.5, wanted.turbo.boost_bar) }, { "dyno", dyno() } }.dump();
	});
}

// The dyno's own work: one of its steps. Slow, so a second worker with a copy of all this does it.
EMSCRIPTEN_KEEPALIVE const char *ngen_sweep(const char *spec, int step, int steps) {
	return safely([&] {
		ngen::SweepOptions quick;
		quick.steps = steps;
		quick.only = step;
		quick.cycles = 3;
		quick.settle_s = 0.3;
		const ngen::CfdCurve curve = ngen::run_cfd_sweep(read(spec), quick);
		if (curve.points.empty())
			throw std::runtime_error("the gas sums went wrong with these parts");
		return curve_json(curve).dump();
	});
}

EMSCRIPTEN_KEEPALIVE const char *ngen_use_curve(const char *curve) {
	return safely([&] {
		world.train.engine.set_curve(curve_from(json::parse(curve)));
		return json{ { "dyno", dyno() } }.dump();
	});
}

EMSCRIPTEN_KEEPALIVE const char *ngen_mode(int preset) {
	return safely([&] {
		world.mode = preset ? ngen::TorqueMode::Preset : ngen::TorqueMode::Cfd;
		world.train.set_mode(world.mode);
		const ngen::DriveSpec &d = world.train.engine.drive;
		return json{ { "idle", d.idle_rpm }, { "redline", d.max_rpm }, { "dyno", dyno() } }.dump();
	});
}

// 0 sounds like Gunkride, 1 more like a real car, and 2 is that one played through recordings of a real
// pipe and street. The one fades into the other.
EMSCRIPTEN_KEEPALIVE const char *ngen_sound(int which) {
	return safely([&] {
		const Sound before = world.which;
		world.which = Sound(std::clamp(which, 0, 2));
		try {
			if (world.sound && world.which != before)
				start_sound(true);
		} catch (...) {
			world.which = before;
			throw;
		}
		return json{ { "sound", int(world.which) } }.dump();
	});
}

EMSCRIPTEN_KEEPALIVE void ngen_drive(double gas, double brake, double clutch, int gear, int automatic, int handbrake, int key, int starter, int antilag, double seat) {
	ngen::DriverInput &d = world.driver;
	d.throttle = std::clamp(gas, 0.0, 1.0);
	d.brake = std::clamp(brake, 0.0, 1.0);
	d.clutch = std::clamp(clutch, 0.0, 1.0);
	d.gear = std::clamp(gear, -1, int(world.train.gearbox.drive.ratios.size()));
	d.automatic = automatic;
	d.handbrake = handbrake;
	world.key = key;
	world.starter = starter;
	world.antilag = antilag;
	world.seat = float(std::clamp(seat, 0.0, 1.0));
}

// Returns how many samples it wrote to ngen_samples().
EMSCRIPTEN_KEEPALIVE int ngen_step() {
	if (!world.sound)
		return 0;
	ngen::CarEngine &engine = world.train.engine;
	engine.ignition = world.key;
	engine.starter = world.starter;
	engine.antilag_allowed = world.antilag;
	world.driver.car_speed = world.speed;
	world.train.step(world.driver);
	roll(ngen::STEP_S);
	world.left += world.rate * ngen::STEP_S;
	const int count = int(world.left);
	world.left -= count;
	samples.resize(size_t(count));
	world.sound->towards(world.now, ngen::controls_from(engine, world.seat), samples.data(), count, world.loud);
	if (world.leaving) {
		static std::vector<float> under;
		under.resize(size_t(count));
		world.leaving->towards(world.leaving_now, ngen::controls_from(engine, world.seat), under.data(), count, world.leaving_loud);
		for (int i = 0; i < count && world.leaving_part > 0; i++) {
			world.leaving_part = std::max(0.0f, world.leaving_part - 4.0f / float(world.rate));
			samples[size_t(i)] += under[size_t(i)] * world.leaving_part * (world.leaving->broken() ? 0 : 1);
			samples[size_t(i)] = std::clamp(samples[size_t(i)], -1.0f, 1.0f);
		}
		if (world.leaving_part <= 0)
			world.leaving.reset();
	}
	if (world.sound->broken()) {
		std::fill(samples.begin(), samples.end(), 0.0f);
		try {
			// Parts that are too wild for the realistic sounds may still work in Gunkride's.
			start_sound(false, Sound::Gunkride);
		} catch (...) {
			world.sound.reset();
		}
	}
	return count;
}

EMSCRIPTEN_KEEPALIVE const float *ngen_samples() { return samples.data(); }

// Everything that moves on the screen, as one row of numbers: first 18 of the car, then 5 for each
// cylinder, then for each pipe its kinds, ends, length, area, the number of cells and their pressures.
EMSCRIPTEN_KEEPALIVE int ngen_look() {
	if (!world.sound)
		return 0;
	world.sound->gas().snapshot(world.gas);
	const ngen::CarEngine &e = world.train.engine;
	const live::TelemetrySnapshot &s = world.gas;
	shown = { float(e.rpm()), float(e.last_shaft_torque), float(e.turbo.boost_bar), float(e.manifold_kpa), float(e.afr()), float(e.coolant_c),
		float(e.oil_c), float(e.exhaust_c), float(e.pop_flash), float(e.vent_flash), float(e.stalled), float(e.cranking), float(e.on_limiter),
		float(world.train.gearbox.place()), float(world.speed), float(e.turbo.pressure), float(s.cylinders.size()), float(s.pipes.size()) };
	for (const live::CylinderState &c : s.cylinders)
		shown.insert(shown.end(), { c.piston, c.intake_lift, c.exhaust_lift, c.pressure_pa, c.crank_deg });
	for (const live::PipeState &p : s.pipes) {
		shown.insert(shown.end(), { float(p.kind[0]), float(p.kind[1]), float(p.to[0]), float(p.to[1]), p.length_m, p.area_m2, float(p.cells) });
		shown.insert(shown.end(), s.pressure_pa.begin() + p.first_cell, s.pressure_pa.begin() + p.first_cell + p.cells);
	}
	return int(shown.size());
}

EMSCRIPTEN_KEEPALIVE const float *ngen_shown() { return shown.data(); }

} // extern "C"
