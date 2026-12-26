// Between the web page and the engine. A worker of the page calls these, always from one thread.
//
// ngen_step() moves everything on by 1/120 s: the driver, the engine, a simple car, and the sound of it.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include <emscripten/emscripten.h>
#include <nlohmann/json.hpp>

#include "core/car_sound.hpp"
#include "core/cfd_dyno.hpp"
#include "core/drivetrain.hpp"
#include "core/engine_body.hpp"
#include "core/live_core.h"
#include "core/loops.hpp"
#include "core/simple_car.hpp"
#include "core/sound_feed.hpp"
#include "core/sound_pack.hpp"
#include "core/topology.hpp"
#include "core/engine_plan.hpp"
#include "core/turbo_sound.hpp"
#include "core/voice.hpp"

using nlohmann::json;

namespace {

struct World {
	int rate = 48000;
	ngen::EngineSpec spec;
	ngen::Powertrain train;
	std::unique_ptr<ngen::Voice> sound;
	ngen::Sound which = ngen::Sound::Gunkride;
	ngen::Place where = ngen::Place::Street;
	live::Controls now;
	float loud = 1, recordings = 1, turbo_loud = ngen::TurboSound::USUAL, screamer = 0;
	ngen::TurboSound turbo;
	ngen::CarSound rest; // Of the car.
	// The one before a change of its parts, which fades out under the new one.
	std::unique_ptr<ngen::Voice> leaving;
	live::Controls leaving_now;
	float leaving_loud = 1, leaving_part = 0;
	live::TelemetrySnapshot gas;
	ngen::DriverInput driver;
	ngen::TorqueMode mode = ngen::TorqueMode::Cfd;
	bool key = true, starter = false, antilag = true;
	float seat = 0;
	float condition = 1, misfire = 0, radiator = 0; // What crashes did to it.
	ngen::SimpleCar car;
	double left = 0; // Samples that didn't fit in the last step.
};

World world;
std::string answer;
std::vector<float> samples, other_ear, shown, corners; // Samples are for the left ear.

std::string file; // The last one that was made to download.
std::vector<ngen::PackedFile> to_pack;

ngen::Heard heard_as(int sound, int place, float recordings, float seat) {
	return { ngen::Sound(std::clamp(sound, 0, 2)), ngen::Place(std::clamp(place, 0, 2)), std::clamp(recordings, 0.0f, 1.0f), std::clamp(seat, 0.0f, 1.0f) };
}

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

// How often the sums went wrong, how often in a row, and how many samples went well since the last time.
int breaks = 0, in_a_row = 0, calm = 0;

void start_sound(bool blend = false, ngen::Sound which = world.which) {
	auto fresh = std::make_unique<ngen::Voice>();
	if (!fresh->load(world.spec, float(world.rate), which, world.where))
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
	in_a_row = 0;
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
		world.car.weigh(mass);
		if (keep) {
			world.train.carry_on(old);
		} else {
			world.car.speed = world.left = 0;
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
			{ "cylinders", world.spec.cylinders() }, { "litres", world.spec.sold_litres() }, { "knock", 1 - ngen::knock_share(wanted, wanted.redline_rpm * 0.5, wanted.turbo.boost_bar) }, { "dyno", dyno() } }.dump();
	});
}

// What the engine looks like from the outside. The corners of all of its parts are in ngen_corners().
EMSCRIPTEN_KEEPALIVE const char *ngen_body(const char *spec) {
	return safely([&] {
		const ngen::EngineBody body = ngen::make_body(read(spec));
		const ngen::EngineLayout &l = body.layout;
		json parts = json::array();
		corners.clear();
		for (const ngen::BodyPart &p : body.parts) {
			parts.push_back({ { "colour", p.colour }, { "rough", p.rough }, { "metal", p.metal }, { "grain", p.grain }, { "turns", p.turns }, { "y", p.y }, { "z", p.z },
				{ "first", corners.size() / 6 }, { "count", p.corners.size() / 6 } });
			corners.insert(corners.end(), p.corners.begin(), p.corners.end());
		}
		return json{ { "layout", { { "banks", l.banks }, { "bank", l.bank }, { "valves", l.valves }, { "all_out", l.all_out }, { "single", l.single }, { "side", l.side }, { "mirrored", l.mirrored }, { "star", l.star }, { "lean", l.lean }, { "x", l.x }, { "pitch", l.pitch } } },
			{ "parts", parts }, { "numbers", corners.size() }, { "cut", body.cut }, { "cut_top", body.cut_top }, { "pulley_x", body.pulley_x }, { "pulley", body.pulley }, { "wheel", body.wheel },
			{ "turn", body.turn }, { "low", body.low }, { "high", body.high } }.dump();
	});
}
EMSCRIPTEN_KEEPALIVE const float *ngen_corners() { return corners.data(); }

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

// An engine of one's own from a few choices, with those put right. It still needs its loudness.
EMSCRIPTEN_KEEPALIVE const char *ngen_plan(const char *text) {
	return safely([&] {
		ngen::EnginePlan plan;
		std::string why;
		if (!ngen::from_json(text, plan, why))
			throw std::runtime_error(why);
		const ngen::EngineSpec spec = ngen::build(plan);
		if (!ngen::validate(spec, why))
			throw std::runtime_error(why);
		return json{ { "plan", json::parse(ngen::to_json(plan)) }, { "spec", json::parse(ngen::to_json(spec)) } }.dump();
	});
}

// Takes some seconds on a phone, so it is not for the worker that plays.
EMSCRIPTEN_KEEPALIVE const char *ngen_loudness(const char *text) {
	return safely([&] {
		ngen::EngineSpec spec = read(text);
		if (!ngen::calibrate(spec, true) || !ngen::calibrate_real(spec, true))
			throw std::runtime_error("it makes no sound");
		return json{ { "spec", json::parse(ngen::to_json(spec)) } }.dump();
	});
}

// --- The sounds of an engine to download. Other workers make the loops, a few at the same time, and one packs them.
// What these make is in ngen_file(), and the answer says how long it is.
EMSCRIPTEN_KEEPALIVE const char *ngen_loops(const char *spec) {
	return safely([&] { return json{ { "count", ngen::list_loops(read(spec)).size() } }.dump(); });
}

EMSCRIPTEN_KEEPALIVE const char *ngen_loop(const char *text, int which, int sound, int place, float recordings, float seat) {
	return safely([&] {
		constexpr int RATE = 48000; // Whatever this phone can play live.
		const ngen::EngineSpec spec = read(text);
		ngen::Loop loop = ngen::list_loops(spec).at(size_t(which));
		ngen::play_loop(loop, spec, heard_as(sound, place, recordings, seat), RATE);
		if (loop.broken)
			throw std::runtime_error("the gas sums went wrong at " + std::to_string(int(loop.rpm)) + " rpm");
		file = ngen::wav_file(loop.sound, RATE, true);
		return json{ { "name", loop.file }, { "size", file.size() } }.dump();
	});
}

EMSCRIPTEN_KEEPALIVE void ngen_pack_add(const char *name, const char *bytes, int size) { to_pack.push_back({ name, std::string(bytes, size_t(size)) }); }

EMSCRIPTEN_KEEPALIVE const char *ngen_pack(const char *text, int sound, int place, float recordings, float seat) {
	return safely([&] {
		const ngen::EngineSpec spec = read(text);
		std::vector<ngen::PackedFile> all = ngen::pack_papers(spec, heard_as(sound, place, recordings, seat));
		std::move(to_pack.begin(), to_pack.end(), std::back_inserter(all));
		to_pack.clear();
		file = ngen::zip_file(ngen::pack_name(spec), all);
		return json{ { "name", ngen::pack_name(spec) }, { "size", file.size() } }.dump();
	});
}

EMSCRIPTEN_KEEPALIVE const char *ngen_file() { return file.data(); }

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

// How loud the turbo is beside the engine, 0 to 1.
EMSCRIPTEN_KEEPALIVE void ngen_turbo(float loud) { world.turbo_loud = std::clamp(loud, 0.0f, 1.0f); }
// And its screamer pipe, which is not there at 0.
EMSCRIPTEN_KEEPALIVE void ngen_screamer(float loud) { world.screamer = std::clamp(loud, 0.0f, 1.0f); }

// How loud the rest of the car is, 0 to 1.
EMSCRIPTEN_KEEPALIVE void ngen_tyres(float loud) { world.rest.tyres = std::clamp(loud, 0.0f, 1.0f); }
EMSCRIPTEN_KEEPALIVE void ngen_gears(float loud) { world.rest.gears = std::clamp(loud, 0.0f, 1.0f); }
// And the wind, which is off until somebody wants it.
EMSCRIPTEN_KEEPALIVE void ngen_wind(float loud) { world.rest.wind = std::clamp(loud, 0.0f, 1.0f); }

// What is left of its power after crashes, how many of its bangs fail, and how broken its radiator is. 0 to 1.
EMSCRIPTEN_KEEPALIVE void ngen_health(float condition, float misfire, float radiator) {
	world.condition = std::clamp(condition, 0.0f, 1.0f);
	world.misfire = std::clamp(misfire, 0.0f, 1.0f);
	world.radiator = std::clamp(radiator, 0.0f, 1.0f);
}

// How much of the recordings is heard in sound 2.
EMSCRIPTEN_KEEPALIVE void ngen_recordings(float share) { world.recordings = std::clamp(share, 0.0f, 1.0f); }

// Goes on with fewer samples, when they take too long to make. The sound starts again, the car doesn't.
EMSCRIPTEN_KEEPALIVE const char *ngen_rate(int rate) {
	return safely([&] {
		const int before = world.rate;
		world.rate = rate;
		try {
			start_sound();
		} catch (...) {
			world.rate = before;
			throw;
		}
		return json{ { "rate", rate } }.dump();
	});
}

// 0 sounds like Gunkride, 1 more like a real car, and 2 is that one played through recordings of a real
// pipe and street. The one fades into the other.
EMSCRIPTEN_KEEPALIVE const char *ngen_sound(int which) {
	return safely([&] {
		const ngen::Sound before = world.which;
		world.which = ngen::Sound(std::clamp(which, 0, 2));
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

// Where the car is, for sound 2: a street, a garage or a tunnel.
EMSCRIPTEN_KEEPALIVE const char *ngen_place(int where) {
	return safely([&] {
		const ngen::Place before = world.where;
		world.where = ngen::Place(std::clamp(where, 0, 2));
		try {
			if (world.sound && world.where != before && world.which == ngen::Sound::Recorded)
				start_sound(true);
		} catch (...) {
			world.where = before;
			throw;
		}
		return json{ { "place", int(world.where) } }.dump();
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
	engine.condition = world.condition;
	engine.damage_misfire = world.misfire;
	engine.radiator_damage = world.radiator;
	world.driver.car_speed = world.car.speed;
	ngen::DriverInput now = world.driver;
	// Asked for the other way, it stops first.
	if (world.car.rolls_against(now.gear))
		now.gear = 0, now.throttle = 0, now.brake = 1;
	world.train.step(now);
	world.car.roll(world.train.wheel_nm, world.train.gearbox.drive.wheel_radius_m, now.brake, now.handbrake, ngen::STEP_S);
	world.left += world.rate * ngen::STEP_S;
	const int count = int(world.left);
	world.left -= count;
	samples.resize(size_t(count));
	other_ear.resize(size_t(count));
	world.sound->set_recordings(world.recordings);
	world.sound->towards(world.now, ngen::controls_from(engine, world.seat), samples.data(), count, world.loud, other_ear.data());
	if (world.leaving) {
		static std::vector<float> under, under_other;
		under.resize(size_t(count));
		under_other.resize(size_t(count));
		world.leaving->towards(world.leaving_now, ngen::controls_from(engine, world.seat), under.data(), count, world.leaving_loud, under_other.data());
		for (int i = 0; i < count && world.leaving_part > 0; i++) {
			world.leaving_part = std::max(0.0f, world.leaving_part - 4.0f / float(world.rate));
			const float part = world.leaving->broken() ? 0 : world.leaving_part;
			samples[size_t(i)] = std::clamp(samples[size_t(i)] + under[size_t(i)] * part, -1.0f, 1.0f);
			other_ear[size_t(i)] = std::clamp(other_ear[size_t(i)] + under_other[size_t(i)] * part, -1.0f, 1.0f);
		}
		if (world.leaving_part <= 0)
			world.leaving.reset();
	}
	ngen::TurboState blows = ngen::turbo_state_from(engine, world.seat);
	blows.screamer = world.screamer;
	world.turbo.add(blows, world.turbo_loud, float(world.rate), samples.data(), count, other_ear.data(), world.sound->beats());
	world.rest.add(ngen::car_state_from(world.train, float(world.car.speed), float(world.car.slip), world.seat), float(world.rate), samples.data(), count, other_ear.data());
	calm = std::min(calm, 1 << 28) + count;
	// Once is bad luck. Parts that are too wild for the realistic sounds may still work in Gunkride's. When even that
	// goes wrong at once it stays silent, or it would load a new one at every step. As in c_api.cpp.
	if (world.sound->broken() && in_a_row <= 3) {
		breaks++;
		const int row = calm < 2 * world.rate ? in_a_row + 1 : 1;
		calm = 0;
		std::fill(samples.begin(), samples.end(), 0.0f);
		std::fill(other_ear.begin(), other_ear.end(), 0.0f);
		in_a_row = row;
		if (row <= 3) {
			try {
				start_sound(false, row > 1 ? ngen::Sound::Gunkride : world.which);
				in_a_row = row;
			} catch (...) {
				in_a_row = 4; // The broken one is silent, and the car drives on.
			}
		}
	}
	return count;
}

// How often the sums went wrong and the sound had to start again, which is a gap. For the tests.
EMSCRIPTEN_KEEPALIVE int ngen_breaks() { return breaks; }

EMSCRIPTEN_KEEPALIVE const float *ngen_samples() { return samples.data(); }
EMSCRIPTEN_KEEPALIVE const float *ngen_right() { return other_ear.data(); } // As many again.

// Everything that moves on the screen, as one row of numbers: first 18 of the car, then 5 for each
// cylinder, then for each pipe its kinds, ends, length, area, the number of cells and their pressures. The
// last ones say for each cylinder how well its last charge burns, near 0 after a misfire.
EMSCRIPTEN_KEEPALIVE int ngen_look() {
	if (!world.sound)
		return 0;
	world.sound->gas().snapshot(world.gas);
	const ngen::CarEngine &e = world.train.engine;
	const live::TelemetrySnapshot &s = world.gas;
	shown = { float(e.rpm()), float(e.last_shaft_torque), float(e.turbo.boost_bar), float(e.manifold_kpa), float(e.afr()), float(e.coolant_c),
		float(e.oil_c), float(e.exhaust_c), float(e.pop_flash), float(e.vent_flash), float(e.stalled), float(e.cranking), float(e.on_limiter),
		float(world.train.gearbox.place()), float(world.car.speed), float(e.turbo.pressure), float(s.cylinders.size()), float(s.pipes.size()) };
	for (const live::CylinderState &c : s.cylinders)
		shown.insert(shown.end(), { c.piston, c.intake_lift, c.exhaust_lift, c.pressure_pa, c.crank_deg });
	for (const live::PipeState &p : s.pipes) {
		shown.insert(shown.end(), { float(p.kind[0]), float(p.kind[1]), float(p.to[0]), float(p.to[1]), p.length_m, p.area_m2, float(p.cells) });
		shown.insert(shown.end(), s.pressure_pa.begin() + p.first_cell, s.pressure_pa.begin() + p.first_cell + p.cells);
	}
	for (const live::CylinderState &c : s.cylinders)
		shown.push_back(c.bang);
	return int(shown.size());
}

EMSCRIPTEN_KEEPALIVE const float *ngen_shown() { return shown.data(); }

} // extern "C"
