// Ngen without a window: dyno runs as CSV, sounds as WAV, and engines as JSON or recipes.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "core/cfd_dyno.hpp"
#include "core/drivetrain.hpp"
#include "core/live_core.h"
#include "core/parallel.hpp"
#include "core/real_voice.hpp"
#include "core/sound_feed.hpp"
#include "core/topology.hpp"
#include "core/engine_plan.hpp"
#include "core/turbo_sound.hpp"
#include "core/loops.hpp"
#include "core/sound_pack.hpp"
#include "core/voice.hpp"

using namespace ngen;

static const char *HELP = R"(ngen_cli [engine] [what to do]

Engine:
  --preset <name>        one of the built in engines, see --list
  --json <file>          an engine that was saved with --export-json
  --plan <file or {...}> an engine of your own in a few choices, such as {"shape":"v90","cylinders":8,"bore_mm":101}.
                         {} shows them all
  --recipe <file>        a recipe for the live engine

What to do:
  --list                 name the built in engines
  --dyno [steady|inertia] torque and power as CSV: held at each speed (the usual), or pulling a roller
  --csv <file>           write that there and not to the screen
  --wav <file>           start it, idle, pull to the limiter, and let go
  --loops <folder>       pieces of a second and a half that repeat, on and off the gas from idle to the limiter
  --zip <file>           those in one file, with how to use them and who to thank
  --mode <cfd|preset>    torque from the gas sums (the usual), or Gunkride's curve
  --throttle <0..1>      for the dyno
  --sound <gunkride|real|recorded>  the sound of the game (the usual), the more realistic one, or that one
                         played through recordings of a real pipe and street
  --place <street|garage|tunnel>  where the car is, with the recordings
  --recordings <0..1>    how much of them is heard, usually all
  --turbo <0..1>         how loud the turbo is beside the engine, usually 0. The games start with 0.6
  --screamer <0..1>      how loud the screamer pipe of a turbo is, usually 0, which is without one
  --stereo               a WAV with a left and a right ear, in the realistic sounds
  --seat <0..1>          0 listens behind the car, 1 in the driver's seat
  --rate <Hz>            of the WAV, usually 48000
  --cfd                  the raw CFD sweep as CSV
  --export-json <file>   save the engine
  --print-recipe         show what the live engine reads
  --calibrate            work out the loudness again, and show it
  --fit <Nm> <rpm> <hp> <rpm>  fit the dyno's copy to the most torque and power of a real engine
  --export-curves <file> save what the dyno measures of all built in engines: .json for the web page, .inc for the library
  --check                run all built in engines and see if they make sense, after --sound with that sound
)";

static bool read_file(const std::string &path, std::string &text) {
	std::ifstream file(path, std::ios::binary);
	if (!file)
		return false;
	text.assign(std::istreambuf_iterator<char>(file), {});
	return true;
}

static bool write_file(const std::string &path, const std::string &bytes) {
	std::ofstream file(path, std::ios::binary);
	file.write(bytes.data(), std::streamsize(bytes.size()));
	file.close();
	return bool(file);
}

static std::string csv(const std::vector<DynoPoint> &points) {
	std::string text = "rpm,torque_nm,power_kw,power_hp,boost_bar,manifold_kpa,air_gps,afr,filling\n";
	char line[256];
	for (const DynoPoint &p : points) {
		snprintf(line, sizeof line, "%.0f,%.1f,%.1f,%.1f,%.3f,%.1f,%.1f,%.2f,%.3f\n", p.rpm, p.torque_nm, p.power_kw, p.power_hp,
				p.boost_bar, p.manifold_kpa, p.air_gps, p.afr, p.filling);
		text += line;
	}
	return text;
}

static std::string csv(const CfdCurve &curve) {
	std::string text = "rpm,open_nm,boosted_nm,closed_nm,friction_nm,filling,boosted_filling,peak_bar\n";
	char line[256];
	for (const CfdPoint &p : curve.points) {
		snprintf(line, sizeof line, "%.0f,%.1f,%.1f,%.1f,%.1f,%.3f,%.3f,%.1f\n", p.rpm, p.open_nm, p.boosted_nm, p.closed_nm,
				p.friction_nm, p.filling, p.boosted_filling, p.peak_bar);
		text += line;
	}
	return text;
}

struct Drive {
	std::vector<float> sound, right; // Right only in stereo, and then the other one is the left ear.
	bool broken = false, started = false;
	double fastest = 0, idle = 0, busy = 0; // Busy is the share of one core that it takes live.
	int bangs = 0;
};

// Gunkride's sound knows nothing of its turbo.
static void start_beats(live::Engine &) {}
static TurboBeats beats_of(const live::Engine &) { return {}; }
static void start_beats(RealVoice &voice) { voice.start_beats(); }

// The starter, idle, a pull with a load to the limiter, a moment on it, and off the gas.
template <class Voice>
static Drive drive_with(Voice &engine, const EngineSpec &spec, const CfdCurve &curve, TorqueMode mode, int rate, float seat, float turbo, float screamer, bool stereo) {
	Drive out;
	const DenormalGuard guard;
	Powertrain train(spec);
	train.set_mode(mode);
	train.engine.set_curve(curve);
	train.engine.warm_up();
	train.engine.stalled = true;
	train.engine.omega_rad_s = 0;
	constexpr double PULL_FROM = 2.4, PULL_S = 6, ON_LIMITER = 0.8, COAST = 3.5;
	const double roller = std::max(DynoBench(train.engine).roller_for(PULL_S) - spec.drive.inertia, 0.0);
	float loud = 1;
	TurboSound whistle;
	live::Controls now = controls_from(train.engine, seat);
	double at = 0, limiter_at = -1, end = PULL_FROM + PULL_S * 4;
	long written = 0;
	const auto start = std::chrono::steady_clock::now();
	for (; at < end; at += STEP_S) {
		DriverInput in;
		if (at >= PULL_FROM && (limiter_at < 0 || at < limiter_at + ON_LIMITER))
			in.throttle = 1;
		if (limiter_at < 0 && train.engine.on_limiter) {
			limiter_at = at;
			end = at + ON_LIMITER + COAST;
		}
		// On the way up it pulls the roller. After that it is free, so it falls back to idle.
		if (in.throttle > 0 && limiter_at < 0)
			in.load_nm = std::max(train.engine.last_shaft_torque, 0.0) * roller / (roller + spec.drive.inertia);
		train.step(in);
		if (at < PULL_FROM)
			out.idle = train.engine.rpm();
		out.fastest = std::max(out.fastest, train.engine.rpm());
		const long until = std::lround((at + STEP_S) * rate);
		const size_t from = out.sound.size();
		out.sound.resize(from + size_t(until - written));
		if (stereo)
			out.right.resize(out.sound.size());
		float *right = stereo ? out.right.data() + from : nullptr;
		start_beats(engine);
		play_towards(engine, now, controls_from(train.engine, seat), out.sound.data() + from, int(until - written), loud, right);
		TurboState blows = turbo_state_from(train.engine, seat);
		blows.screamer = screamer;
		if (turbo > 0 || screamer > 0)
			whistle.add(blows, turbo, float(rate), out.sound.data() + from, int(until - written), right, beats_of(engine));
		written = until;
	}
	out.busy = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count() * rate / double(written);
	out.started = limiter_at > 0;
	out.broken = engine.broken;
	return out;
}

static Drive drive(const EngineSpec &spec, const CfdCurve &curve, TorqueMode mode, int rate, float seat, Sound sound, float recordings = 1, float turbo = 0, bool stereo = false, Place place = Place::Street, float screamer = 0) {
	Drive out;
	if (sound != Sound::Gunkride) {
		RealVoice voice;
		voice.recorded = sound == Sound::Recorded;
		voice.recordings = recordings;
		voice.where = place;
		if (voice.load(spec, float(rate))) {
			out = drive_with(voice, spec, curve, mode, rate, seat, turbo, screamer, stereo);
			out.bangs = voice.gas.bangs;
			return out;
		}
	} else {
		live::Engine engine;
		if (engine.load(make_recipe(spec), float(rate))) {
			out = drive_with(engine, spec, curve, mode, rate, seat, turbo, screamer, stereo);
			out.bangs = engine.bangs;
			return out;
		}
	}
	out.broken = true;
	return out;
}

struct SoundStats {
	size_t strange = 0;
	double peak = 0, rms = 0, low = 0; // Low is the share of the power below 180 Hz.
};

static SoundStats look_at(const std::vector<float> &sound, int rate) {
	SoundStats s;
	const double part = 1 - std::exp(-2 * 3.14159265358979 * 180 / rate);
	double one = 0, two = 0, all = 0, low = 0;
	for (float x : sound) {
		if (!std::isfinite(x)) {
			s.strange++;
			continue;
		}
		one += part * (x - one);
		two += part * (one - two);
		s.peak = std::max(s.peak, double(std::fabs(x)));
		all += double(x) * x;
		low += two * two;
	}
	s.rms = std::sqrt(all / std::max<size_t>(sound.size(), 1));
	s.low = all > 0 ? low / all : 0;
	return s;
}

static const DynoPoint &best(const std::vector<DynoPoint> &points, double DynoPoint::*what) {
	return *std::max_element(points.begin(), points.end(), [&](const DynoPoint &a, const DynoPoint &b) { return a.*what < b.*what; });
}

static int fail(const std::string &what) {
	fprintf(stderr, "ngen_cli: %s\n", what.c_str());
	return 1;
}

static int export_curves(const std::string &path) {
	nlohmann::json all = nlohmann::json::object();
	for (const std::string &name : preset_names()) {
		EngineSpec spec;
		find_preset(name, spec);
		const CfdCurve curve = run_cfd_sweep(spec);
		if (!curve.ok())
			return fail("the gas sums of " + name + " went wrong");
		nlohmann::json points = nlohmann::json::array();
		for (const CfdPoint &p : curve.points)
			points.push_back({ p.rpm, p.open_nm, p.boosted_nm, p.closed_nm, p.friction_nm, p.filling, p.boosted_filling, p.peak_bar });
		all[name] = { { "boost", curve.boost_bar }, { "points", points } };
	}
	std::ofstream file(path);
	if (path.size() > 4 && path.compare(path.size() - 4, 4, ".inc") == 0) {
		// For src/core/built_in_curves.inc.
		file << "// Made by ngen_cli --export-curves, see built_in_curve(). Not for editing.\n";
		for (const auto &[name, curve] : all.items()) {
			file << "{ \"" << name << "\", " << curve["boost"] << ", {\n";
			for (const auto &p : curve["points"]) {
				std::string row;
				for (const auto &v : p) {
					char text[32];
					snprintf(text, sizeof text, "%s%.6g", row.empty() ? "" : ", ", v.get<double>());
					row += text;
				}
				file << "\t{ " << row << " },\n";
			}
			file << "} },\n";
		}
	} else
		file << all.dump();
	return file.good() ? 0 : fail("can't write " + path);
}

static int check_all(Sound sound) {
	struct Tested {
		EngineSpec spec;
		CfdCurve curve;
		std::vector<DynoPoint> points;
		Drive played;
		std::string why;
	};
	std::vector<Tested> all(preset_names().size());
	for (size_t i = 0; i < all.size(); i++) {
		Tested &t = all[i];
		EngineSpec again;
		find_preset(preset_names()[i], t.spec);
		if (!validate(t.spec, t.why))
			continue;
		if (!from_json(to_json(t.spec), again, t.why) || make_recipe(again) != make_recipe(t.spec) || to_json(again) != to_json(t.spec)) {
			t.why = "doesn't survive JSON " + t.why;
			continue;
		}
		// The sweep already uses all cores.
		t.curve = run_cfd_sweep(t.spec);
		CarEngine engine(t.spec);
		engine.set_curve(t.curve);
		t.points = DynoBench(engine).constant_rpm();
		if (!t.curve.ok() || t.points.empty())
			t.why = "has no curve";
		CfdCurve built;
		if (!built_in_curve(t.spec, built))
			t.why = "is missing in built_in_curves.inc";
		for (const CfdPoint &p : t.curve.points)
			if (std::fabs(built.at(p.rpm).boosted_nm - p.boosted_nm) > 0.02 * t.curve.peak_nm())
				t.why = "has changed since built_in_curves.inc was made";
	}
	parallel_for(int(all.size()), [&](int i) {
		if (all[i].why.empty())
			all[i].played = drive(all[i].spec, all[i].curve, TorqueMode::Cfd, 48000, 0, sound);
	});
	int wrong = 0;
	printf("%-18s %7s %14s %14s %6s %5s %5s %5s\n", "engine", "litres", "Nm at rpm", "hp at rpm", "peak", "rms", "low", "core");
	for (const Tested &t : all) {
		const EngineSpec &spec = t.spec;
		if (!t.why.empty()) {
			printf("%-18s %s\n", spec.name.c_str(), t.why.c_str());
			wrong++;
			continue;
		}
		const SoundStats s = look_at(t.played.sound, 48000);
		const DynoPoint &nm = best(t.points, &DynoPoint::torque_nm), &hp = best(t.points, &DynoPoint::power_hp);
		// Mean pressure on the pistons over a cycle, which hardly depends on how big an engine is.
		const double bar = nm.torque_nm * 4 * 3.14159265 / (spec.litres() * 1e-3) / 1e5;
		// More than any car on the road has, and more still for one with a boost that only race cars ever had.
		const double most = 35 + 20 * std::max(spec.turbo.boost_bar - 1.5, 0.0);
		// An engine that bangs this quickly at half its revs has hardly any sound as low as 180 Hz.
		const bool rumbles = spec.redline_rpm / 2 / 120 * spec.cylinders() < 400;
		const bool fine = !t.played.broken && s.strange == 0 && t.played.started && s.rms > 0.02 && (!rumbles || s.low > 0.05) && bar > 3 && bar < most;
		printf("%-18s %7.2f %6.0f at %5.0f %5.0f at %5.0f %6.2f %5.2f %5.2f %5.2f %s\n", spec.name.c_str(), spec.sold_litres(), nm.torque_nm, nm.rpm,
				hp.power_hp, hp.rpm, s.peak, s.rms, s.low, t.played.busy, fine ? "ok" : "WRONG");
		wrong += !fine;
	}
	return wrong != 0;
}


int main(int count, char **words) {
	std::string preset, plan, json, recipe, csv_path, wav_path, json_path, loops_path, zip_path, dyno;
	Sound sound = Sound::Gunkride;
	bool print_recipe = false, loudness = false, sweep = false;
	TorqueMode mode = TorqueMode::Cfd;
	double throttle = 1, seat = 0, recordings = 1, turbo = 0, screamer = 0, rate = 48000, fit_hp = 0;
	bool stereo = false;
	Place place = Place::Street;
	DynoTarget fit;
	for (int i = 1; i < count; i++) {
		const std::string word = words[i];
		auto text = [&](std::string &to) {
			if (i + 1 >= count)
				return false;
			to = words[++i];
			return true;
		};
		auto number = [&](double &to, double low, double high) {
			std::string value;
			if (!text(value))
				return false;
			char *end = nullptr;
			to = std::strtod(value.c_str(), &end);
			return end != value.c_str() && *end == 0 && to >= low && to <= high;
		};
		bool fine = true;
		std::string value;
		if (word == "--help" || word == "-h") {
			fputs(HELP, stdout);
			return 0;
		} else if (word == "--list") {
			for (const std::string &name : preset_names()) {
				EngineSpec spec;
				find_preset(name, spec);
				printf("%-18s %s\n", name.c_str(), spec.about.c_str());
			}
			return 0;
		} else if (word == "--export-curves") {
			if (text(value))
				return export_curves(value);
			fine = false;
		} else if (word == "--check") {
			return check_all(sound);
		} else if (word == "--dyno") {
			dyno = "steady";
			if (i + 1 < count && words[i + 1][0] != '-')
				dyno = words[++i];
			fine = dyno == "steady" || dyno == "inertia";
		} else if (word == "--mode") {
			fine = text(value) && (value == "cfd" || value == "preset");
			mode = value == "preset" ? TorqueMode::Preset : TorqueMode::Cfd;
		} else if (word == "--sound") {
			fine = text(value) && (value == "real" || value == "gunkride" || value == "recorded");
			sound = value == "real" ? Sound::Real : value == "recorded" ? Sound::Recorded : Sound::Gunkride;
		} else if (word == "--place") {
			fine = text(value) && (value == "street" || value == "garage" || value == "tunnel");
			place = value == "tunnel" ? Place::Tunnel : value == "garage" ? Place::Garage : Place::Street;
		} else if (word == "--stereo") {
			stereo = fine = true;
		} else if (word == "--loops") {
			fine = text(loops_path);
		} else if (word == "--zip") {
			fine = text(zip_path);
		} else if (word == "--turbo") {
			fine = number(turbo, 0, 1);
		} else if (word == "--screamer") {
			fine = number(screamer, 0, 1);
		} else if (word == "--recordings") {
			fine = number(recordings, 0, 1);
		} else if (word == "--preset") {
			fine = text(preset);
		} else if (word == "--plan") {
			fine = text(plan);
		} else if (word == "--json") {
			fine = text(json);
		} else if (word == "--recipe") {
			fine = text(recipe);
		} else if (word == "--csv") {
			fine = text(csv_path);
		} else if (word == "--wav") {
			fine = text(wav_path);
		} else if (word == "--export-json") {
			fine = text(json_path);
		} else if (word == "--throttle") {
			fine = number(throttle, 0, 1);
		} else if (word == "--seat") {
			fine = number(seat, 0, 1);
		} else if (word == "--rate") {
			fine = number(rate, 16000, 192000);
		} else if (word == "--fit") {
			fine = number(fit.torque_nm, 1, 1e5) && number(fit.torque_rpm, 100, 25000) && number(fit_hp, 1, 1e5) && number(fit.power_rpm, 100, 25000);
			fit.power_kw = fit_hp * 0.745699872;
		} else if (word == "--print-recipe") {
			print_recipe = true;
		} else if (word == "--calibrate") {
			loudness = true;
		} else if (word == "--cfd") {
			sweep = true;
		} else {
			return fail("don't know " + word + ", see --help");
		}
		if (!fine)
			return fail("something is wrong with what comes after " + word + ", see --help");
	}

	EngineSpec spec;
	std::string text, why;
	if (!preset.empty()) {
		if (!find_preset(preset, spec))
			return fail("no engine is called " + preset + ", see --list");
	} else if (!plan.empty()) {
		EnginePlan wanted;
		if ((plan[0] == '{' ? text = plan, false : !read_file(plan, text)) || !from_json(text, wanted, why))
			return fail(plan + ": " + (why.empty() ? "can't read it" : why));
		spec = build(wanted);
		fprintf(stderr, "%s\n%s\n", spec.about.c_str(), to_json(wanted).c_str());
		if (!validate(spec, why))
			return fail(why);
	} else if (!json.empty()) {
		if (!read_file(json, text) || !from_json(text, spec, why))
			return fail(json + ": " + (why.empty() ? "can't read it" : why));
	} else if (!recipe.empty()) {
		if (!read_file(recipe, text) || !spec_from_recipe(text, spec, why))
			return fail(recipe + ": " + (why.empty() ? "can't read it" : why));
	} else {
		fputs(HELP, stderr);
		return 1;
	}
	if ((loudness || spec.voice.top <= 0) && !calibrate(spec))
		return fail("this engine makes no sound");
	if ((loudness || (sound != Sound::Gunkride && spec.voice.real_top <= 0)) && !calibrate_real(spec))
		return fail("this engine makes no realistic sound");
	if (loudness)
		printf("top %.6g trim %.3g real_top %.4g\n", spec.voice.top, spec.voice.trim, spec.voice.real_top);
	if (fit_hp > 0) {
		const double off = fit_dyno(spec, fit);
		if (off < 0)
			return fail("couldn't fit this engine");
		printf("flow %.3g heat %.3g overlap %.3g intake_later %.3g choke_mach %.2f boost_full_rpm %.0f, %.1f%% off\n", spec.dyno.flow, spec.dyno.heat, spec.dyno.overlap, spec.dyno.intake_later, spec.dyno.choke_mach, spec.dyno.boost_full_rpm, 100 * off);
	}
	if (print_recipe)
		fputs(make_recipe(spec).c_str(), stdout);
	if (!json_path.empty() && !write_file(json_path, to_json(spec)))
		return fail("can't write " + json_path);
	if (!loops_path.empty() || !zip_path.empty()) {
		const Heard heard{ sound, place, float(recordings), float(seat) };
		const std::vector<Loop> loops = make_loops(spec, heard, int(rate));
		for (const Loop &loop : loops)
			if (loop.broken)
				return fail("the live engine broke in " + loop.file);
		if (!loops_path.empty()) {
			std::error_code wrong;
			std::filesystem::create_directories(loops_path, wrong);
			for (const Loop &loop : loops)
				if (!write_file((std::filesystem::path(loops_path) / loop.file).string(), wav_file(loop.sound, int(rate), true)))
					return fail("can't write " + loops_path + "/" + loop.file);
			fprintf(stderr, "%s: %zu loops\n", loops_path.c_str(), loops.size());
		}
		if (!zip_path.empty() && !write_file(zip_path, pack_sounds(spec, heard, loops, int(rate))))
			return fail("can't write " + zip_path);
	}
	if (dyno.empty() && wav_path.empty() && !sweep)
		return 0;

	CfdCurve curve;
	if (mode == TorqueMode::Cfd || sweep) {
		const auto start = std::chrono::steady_clock::now();
		curve = run_cfd_sweep(spec);
		if (!curve.ok())
			return fail("the gas sums of this engine went wrong");
		fprintf(stderr, "CFD sweep: %.2f s\n", std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count());
	}
	if (sweep)
		fputs(csv(curve).c_str(), stdout);
	if (!dyno.empty()) {
		CarEngine engine(spec);
		engine.set_mode(mode);
		engine.set_curve(curve);
		const DynoBench bench(engine);
		const std::vector<DynoPoint> points = dyno == "inertia" ? bench.inertia(throttle) : bench.constant_rpm(throttle);
		if (points.empty())
			return fail("the engine didn't pull on the dyno");
		if (csv_path.empty())
			fputs(csv(points).c_str(), stdout);
		else if (!write_file(csv_path, csv(points)))
			return fail("can't write " + csv_path);
		const DynoPoint &nm = best(points, &DynoPoint::torque_nm), &hp = best(points, &DynoPoint::power_hp);
		fprintf(stderr, "%s, %.2f litres: %.0f Nm at %.0f rpm, %.0f hp at %.0f rpm\n", spec.name.c_str(), spec.sold_litres(), nm.torque_nm, nm.rpm, hp.power_hp, hp.rpm);
	}
	if (!wav_path.empty()) {
		const Drive played = drive(spec, curve, mode, int(rate), float(seat), sound, float(recordings), float(turbo), stereo, place, float(screamer));
		const SoundStats s = look_at(played.sound, int(rate));
		if (played.broken || s.strange > 0)
			return fail("the live engine broke, so there is no sound");
		if (!write_file(wav_path, wav_file(played.sound, int(rate), false, played.right)))
			return fail("can't write " + wav_path);
		fprintf(stderr, "%s: %.1f s, idle %.0f rpm, up to %.0f rpm, peak %.2f, rms %.3f, %.0f%% of the power below 180 Hz, %d bangs, %.2f of a core\n",
				wav_path.c_str(), played.sound.size() / rate, played.idle, played.fastest, s.peak, s.rms, 100 * s.low, played.bangs, played.busy);
	}
	return 0;
}
