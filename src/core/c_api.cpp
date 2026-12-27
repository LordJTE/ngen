// The C side of Ngen, see include/ngen/engine_sim.h.
//
// One thread owns the handle: it loads, sets the controls and steps the physics. A second one may call
// esim_render_audio() at the same time, and never waits: new engines and snapshots change hands behind
// doors that the audio thread only tries. A third one sweeps the CFD dyno after a load.
#include "ngen/engine_sim.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "car_sound.hpp"
#include "cfd_dyno.hpp"
#include "drivetrain.hpp"
#include "engine_plan.hpp"
#include "live_core.h"
#include "parallel.hpp"
#include "real_voice.hpp"
#include "sound_feed.hpp"
#include "topology.hpp"
#include "turbo_sound.hpp"
#include "voice.hpp"

namespace {

// What the audio thread has to know, without a lock.
struct Wishes {
	std::atomic<float> rpm{ 900 }, gas{ 0 }, seat{ 0 }, recordings{ 1 }, boost_bar{ 0 }, warmth{ 0.8f }, condition{ 1 }, misfire{ 0 };
	std::atomic<bool> spark{ true }, running{ true }, cranking{ false }, antilag{ false };

	std::atomic<float> turbo_loud{ ngen::TurboSound::USUAL }, spin{ 0 }, full_hz{ 0 }, bar{ 0 }, vented{ 0 }, load{ 0 }, wasted{ 0 }, screamer{ 0 };
	std::atomic<bool> chatters{ false }, quiet{ false };
	std::atomic<int> shafts{ 1 };
	std::atomic<ngen::Charger> charger{ ngen::Charger::Turbo };
	std::atomic<uint32_t> vents{ 0 };

	std::atomic<float> tyres_loud{ 0 }, gears_loud{ 0 }, wind_loud{ 0 }, speed{ 0 }, wheel_turns{ 0 }, ratio{ 0 }, pull{ 0 }, slip{ 0 };
	std::atomic<int> place{ 0 };
	std::atomic<float> heard{ 1 };
	std::atomic<bool> racing{ false };

	void set(const ngen::Powertrain &train, const esim_controls_t &controls) {
		const ngen::CarState s = ngen::car_state_from(train, controls.car_speed_mps, 0, controls.seat_blend);
		speed = s.speed, wheel_turns = s.wheel_turns, ratio = s.ratio, pull = s.pull, racing = s.racing, place = s.place;
		set(train.engine, controls.seat_blend);
	}
	ngen::CarState car() const {
		ngen::CarState s;
		s.speed = speed, s.wheel_turns = wheel_turns, s.ratio = ratio, s.pull = pull, s.slip = slip, s.seat = seat;
		s.place = place, s.racing = racing;
		return s;
	}
	void set(const ngen::CarEngine &engine, float its_seat) {
		set(ngen::controls_from(engine, its_seat));
		const ngen::TurboState t = ngen::turbo_state_from(engine, its_seat);
		spin = t.spin, full_hz = t.full_hz, bar = t.bar, vented = t.vented, chatters = t.chatters;
		quiet = t.quiet, shafts = t.shafts;
		charger = t.kind, load = t.load, wasted = t.wasted;
		vents = t.vents; // Last, because this one says that there is something new.
	}
	ngen::TurboState turbo() const {
		ngen::TurboState t;
		t.vents = vents;
		t.spin = spin, t.full_hz = full_hz, t.bar = bar, t.vented = vented, t.chatters = chatters;
		t.quiet = quiet, t.shafts = shafts;
		t.kind = charger, t.load = load, t.wasted = wasted, t.screamer = screamer;
		t.gas = gas, t.seat = seat;
		return t;
	}
	void set(const live::Controls &c) {
		rpm = c.rpm, gas = c.gas, seat = c.seat, boost_bar = c.boost_bar;
		warmth = c.warmth, condition = c.condition, misfire = c.misfire;
		spark = c.spark, running = c.running, cranking = c.cranking, antilag = c.antilag;
	}
	live::Controls get() const {
		live::Controls c;
		c.has_sim = true;
		c.rpm = rpm, c.gas = gas, c.seat = seat, c.boost_bar = boost_bar;
		c.warmth = warmth, c.condition = condition, c.misfire = misfire;
		c.spark = spark, c.running = running, c.cranking = cranking, c.antilag = antilag;
		if (bar > 0 && charger == ngen::Charger::Turbo)
			c.spin = spin, c.wasted = wasted;
		return c;
	}
};

float number(float value, float low, float high) {
	return std::isfinite(value) ? std::clamp(value, low, high) : std::clamp(0.0f, low, high);
}

} // namespace

struct esim_handle {
	explicit esim_handle(float its_rate) : rate(its_rate) {
		shown.reserve();
		heard.reserve();
		controls.ignition_on = 1;
		controls.condition = 1;
	}
	~esim_handle() { stop_sweep(); }

	// --- The owner's side
	const float rate;
	ngen::EngineSpec spec;
	ngen::Powertrain train;
	ngen::TorqueMode mode = ngen::TorqueMode::Cfd;
	esim_controls_t controls{};
	double time_left = 0;
	bool loaded = false;
	// How often the gas sums went wrong in a row, and how long they went well since the last time.
	int breaks = 0;
	double calm_s = 0;
	bool gave_up = false;
	ngen::Sound sound = ngen::Sound::Gunkride;
	ngen::Place place = ngen::Place::Street;
	bool light = false;

	// --- The audio thread's side
	std::unique_ptr<ngen::Voice> playing;
	live::Controls now;
	float loud = 1;
	// The one before, which fades out under the new one.
	std::unique_ptr<ngen::Voice> leaving;
	live::Controls leaving_now;
	float leaving_loud = 1, leaving_part = 0;
	live::TelemetrySnapshot heard;
	ngen::TurboSound turbo;
	ngen::CarSound car;
	float heard_now = -1; // How loud all of it is. Below 0 before the first sound.
	bool asleep = false;

	// --- What changes hands
	Wishes wishes;
	std::atomic<bool> broken{ false }; // The sums of the engine that plays went wrong.
	std::mutex engine_door;
	std::unique_ptr<ngen::Voice> coming, retired;
	bool has_coming = false;
	std::mutex snapshot_door;
	live::TelemetrySnapshot shown;

	// --- The dyno beside the game
	std::thread sweeper;
	std::atomic<bool> cancel{ false };
	std::mutex curve_door;
	ngen::CfdCurve curve;
	bool has_curve = false;
	bool sweeping = false; // Behind the same door.

	void stop_sweep() {
		cancel = true;
		if (sweeper.joinable())
			sweeper.join();
		cancel = false;
		std::lock_guard<std::mutex> inside(curve_door);
		sweeping = false;
	}

	// A fresh live engine for the audio thread, which picks it up at its next block.
	bool send_engine(ngen::Sound which) {
		const auto empty = [this] {
			auto made = std::make_unique<ngen::Voice>();
			made->light = light;
			return made;
		};
		auto fresh = empty();
		if (!fresh->load(spec, rate, which, place)) {
			// Parts that are too wild for the realistic sounds may still work in Gunkride's.
			fresh = empty();
			if (which == ngen::Sound::Gunkride || !fresh->load(spec, rate, ngen::Sound::Gunkride))
				return false;
		}
		{
			// So that telemetry shows the new engine before its first sound.
			std::lock_guard<std::mutex> inside(snapshot_door);
			fresh->gas().snapshot(shown);
		}
		std::unique_ptr<ngen::Voice> old, unused;
		std::lock_guard<std::mutex> inside(engine_door);
		old = std::move(retired);
		unused = std::move(coming);
		coming = std::move(fresh);
		has_coming = true;
		broken = false;
		return true;
	}

	// Because somebody asked for it, and not to mend the last one.
	bool change_engine() {
		if (!send_engine(sound))
			return false;
		breaks = 0, calm_s = 0;
		gave_up = false;
		return true;
	}

	// Once is bad luck, so then it starts again. Parts that are too wild for the realistic sounds may still work in
	// Gunkride's. When even that goes wrong at once it stays silent, or it would load a new one at every step.
	void mend() {
		{
			std::lock_guard<std::mutex> inside(engine_door);
			// One that waits for the audio thread may do better than the one that still plays.
			if (!broken || has_coming || gave_up)
				return;
		}
		breaks = calm_s < 2 ? breaks + 1 : 1;
		calm_s = 0;
		if (breaks > 3 || !send_engine(breaks > 1 ? ngen::Sound::Gunkride : sound))
			gave_up = true;
	}

	bool use(ngen::EngineSpec wanted, bool keep = false) {
		if (wanted.voice.top <= 0 && !ngen::calibrate(wanted))
			return false;
		const ngen::EngineSpec before = std::move(spec);
		spec = std::move(wanted);
		if (!change_engine()) {
			spec = before;
			return false;
		}
		// Not sooner: when the new one is refused, the old one still needs its curve.
		stop_sweep();
		loaded = true;
		const ngen::Powertrain was = std::move(train);
		train = ngen::Powertrain(spec);
		train.set_mode(mode);
		// Until the dyno is done, other parts drive like the ones before.
		if (keep && was.engine.measured().ok())
			train.engine.set_curve(was.engine.measured());
		if (keep)
			train.carry_on(was);
		else
			time_left = 0;
		wishes.set(train, controls);
		{
			std::lock_guard<std::mutex> inside(curve_door);
			has_curve = false;
		}
		if (ngen::CfdCurve known; ngen::built_in_curve(spec, known)) {
			train.engine.set_curve(std::move(known));
			return true;
		}
		{
			std::lock_guard<std::mutex> inside(curve_door);
			sweeping = true;
		}
		// Until this is done it drives with the preset's curve.
		sweeper = std::thread([this, tested = spec] {
			ngen::SweepOptions options;
			options.cancel = &cancel;
			ngen::CfdCurve found = ngen::run_cfd_sweep(tested, options);
			std::lock_guard<std::mutex> inside(curve_door);
			sweeping = false;
			if (cancel || !found.ok())
				return;
			curve = std::move(found);
			has_curve = true;
		});
		return true;
	}

	void take_curve() {
		std::unique_lock<std::mutex> inside(curve_door, std::try_to_lock);
		if (inside && has_curve) {
			train.engine.set_curve(std::move(curve));
			has_curve = false;
		}
	}

	void step(double seconds) {
		take_curve();
		{
			std::unique_ptr<ngen::Voice> old;
			std::lock_guard<std::mutex> inside(engine_door);
			old = std::move(retired);
		}
		calm_s += seconds;
		if (loaded)
			mend();
		ngen::CarEngine &engine = train.engine;
		engine.ignition = controls.ignition_on != 0;
		engine.starter = controls.starter != 0;
		engine.antilag_allowed = controls.antilag != 0;
		engine.condition = controls.condition;
		engine.radiator_damage = controls.radiator_damage;
		engine.damage_misfire = controls.extra_misfire;
		ngen::DriverInput in;
		in.throttle = controls.throttle;
		in.brake = controls.brake;
		in.clutch = controls.clutch_pedal;
		in.kick = controls.clutch_kick;
		in.car_speed = controls.car_speed_mps;
		in.gear = controls.gear;
		in.automatic = controls.automatic != 0;
		in.handbrake = controls.handbrake != 0;
		in.load_nm = controls.road_load_nm;
		// In neutral the brake is that of the dyno, which can hold any engine.
		in.hold_nm = 1.5 * controls.brake * engine.strongest_nm();
		// A game that hung for a moment shouldn't make it hang longer.
		time_left = std::min(time_left + seconds, 0.25);
		while (time_left >= ngen::STEP_S - 1e-9) {
			time_left -= ngen::STEP_S;
			train.step(in);
		}
		wishes.set(train, controls);
	}

	// With right it is stereo, and out is the left ear.
	void render(float *out, int frames, float *right = nullptr) {
		const ngen::DenormalGuard guard;
		if (std::unique_lock<std::mutex> inside(engine_door, std::try_to_lock); inside && !retired) {
			// The owner frees the old one. That could take too long here.
			if (leaving && leaving_part <= 0)
				retired = std::move(leaving);
			if (has_coming && !leaving) {
				leaving = std::move(playing);
				leaving_now = now, leaving_loud = loud;
				leaving_part = leaving && !leaving->broken() ? 1.0f : 0.0f;
				playing = std::move(coming);
				has_coming = false;
				broken = false;
				now = wishes.get();
			}
		}
		if (!playing) {
			std::fill(out, out + frames, 0.0f);
			if (right)
				std::fill(right, right + frames, 0.0f);
			return;
		}
		const float wanted = wishes.heard;
		if (heard_now < 0)
			heard_now = wanted;
		if (wanted <= 0 && heard_now <= 1e-4f) {
			heard_now = 0, leaving_part = 0;
			asleep = true;
			std::fill(out, out + frames, 0.0f);
			if (right)
				std::fill(right, right + frames, 0.0f);
			return;
		}
		if (asleep) {
			// The revs and gears of back then would be heard sliding to those of now.
			asleep = false;
			now = wishes.get();
			loud = ngen::loudness_for(now);
			turbo.wake(wishes.vents);
			car = ngen::CarSound();
		}
		playing->set_recordings(wishes.recordings);
		playing->towards(now, wishes.get(), out, frames, loud, right);
		for (int done = 0; done < frames && leaving && leaving_part > 0;) {
			float under[256], under_right[256];
			const int count = std::min(256, frames - done);
			leaving->towards(leaving_now, wishes.get(), under, count, leaving_loud, right ? under_right : nullptr);
			for (int i = 0; i < count; i++) {
				leaving_part = leaving->broken() ? 0 : std::max(0.0f, leaving_part - 5 / rate);
				out[done + i] = std::clamp(out[done + i] + under[i] * leaving_part, -1.0f, 1.0f);
				if (right)
					right[done + i] = std::clamp(right[done + i] + under_right[i] * leaving_part, -1.0f, 1.0f);
			}
			done += count;
		}
		turbo.add(wishes.turbo(), wishes.turbo_loud, rate, out, frames, right, playing->beats());
		car.tyres = wishes.tyres_loud, car.gears = wishes.gears_loud, car.wind = wishes.wind_loud;
		car.add(wishes.car(), rate, out, frames, right);
		if (wanted != 1 || heard_now != 1) {
			const float quick = 1 - std::exp(-60 / rate); // It follows in about 20 ms.
			for (int i = 0; i < frames; i++) {
				heard_now += (wanted - heard_now) * quick;
				out[i] *= heard_now;
				if (right)
					right[i] *= heard_now;
			}
			if (std::fabs(wanted - heard_now) < 1e-4f)
				heard_now = wanted;
		}
		if (playing->broken())
			broken = true;
		playing->gas().snapshot(heard);
		if (std::unique_lock<std::mutex> inside(snapshot_door, std::try_to_lock); inside)
			std::swap(shown, heard);
	}
};

// Nothing may be thrown through C.
template <class Work>
static int safely(Work work) noexcept {
	try {
		return work() ? 1 : 0;
	} catch (...) {
		return 0;
	}
}

extern "C" {

esim_handle_t *esim_create(float sample_rate_hz) {
	esim_handle_t *made = nullptr;
	if (!(sample_rate_hz >= 16000 && sample_rate_hz <= 192000))
		return nullptr;
	safely([&] {
		made = new esim_handle(sample_rate_hz);
		return true;
	});
	return made;
}

void esim_destroy(esim_handle_t *ctx) {
	delete ctx;
}

int esim_load_preset(esim_handle_t *ctx, const char *preset_name) {
	return ctx && preset_name && safely([&] {
		ngen::EngineSpec spec;
		return ngen::find_preset(preset_name, spec) && ctx->use(std::move(spec));
	});
}

int esim_load_json(esim_handle_t *ctx, const char *json_utf8) {
	return ctx && json_utf8 && safely([&] {
		ngen::EngineSpec spec;
		std::string why;
		return ngen::from_json(json_utf8, spec, why) && ctx->use(std::move(spec));
	});
}

int esim_load_plan(esim_handle_t *ctx, const char *plan_json_utf8) {
	return ctx && plan_json_utf8 && safely([&] {
		ngen::EnginePlan plan;
		std::string why;
		if (!ngen::from_json(plan_json_utf8, plan, why))
			return false;
		ngen::EngineSpec spec = ngen::build(plan);
		// Both, so that its JSON is complete whichever sound it has now.
		return ngen::validate(spec, why) && ngen::calibrate(spec) && ngen::calibrate_real(spec) && ctx->use(std::move(spec));
	});
}

int esim_load_recipe(esim_handle_t *ctx, const char *recipe_utf8) {
	return ctx && recipe_utf8 && safely([&] {
		ngen::EngineSpec spec;
		std::string why;
		return ngen::spec_from_recipe(recipe_utf8, spec, why) && ctx->use(std::move(spec));
	});
}

int esim_tune_json(esim_handle_t *ctx, const char *json_utf8) {
	return ctx && json_utf8 && safely([&] {
		ngen::EngineSpec spec;
		std::string why;
		return ngen::from_json(json_utf8, spec, why) && ctx->use(std::move(spec), ctx->loaded);
	});
}

uint32_t esim_get_json(esim_handle_t *ctx, char *out_utf8, uint32_t size) {
	uint32_t length = 0;
	safely([&] {
		if (!ctx || !ctx->loaded)
			return false;
		const std::string text = ngen::to_json(ctx->spec);
		length = uint32_t(text.size());
		if (out_utf8 && size) {
			const uint32_t fits = std::min(length, size - 1);
			std::memcpy(out_utf8, text.data(), fits);
			out_utf8[fits] = 0;
		}
		return true;
	});
	return length;
}

int esim_set_sound(esim_handle_t *ctx, esim_sound_t sound) {
	if (!ctx || sound < ESIM_SOUND_GAME || sound > ESIM_SOUND_RECORDED)
		return 0;
	const ngen::Sound before = ctx->sound, wanted = ngen::Sound(sound);
	if (before == wanted)
		return 1;
	ctx->sound = wanted;
	if (!ctx->loaded || safely([&] { return ctx->change_engine(); }))
		return 1;
	ctx->sound = before;
	return 0;
}

int esim_set_place(esim_handle_t *ctx, esim_place_t place) {
	if (!ctx || place < ESIM_PLACE_STREET || place > ESIM_PLACE_TUNNEL)
		return 0;
	const ngen::Place before = ctx->place, wanted = ngen::Place(place);
	if (before == wanted)
		return 1;
	ctx->place = wanted;
	if (!ctx->loaded || ctx->sound != ngen::Sound::Recorded || safely([&] { return ctx->change_engine(); }))
		return 1;
	ctx->place = before;
	return 0;
}

int esim_set_light(esim_handle_t *ctx, int light) {
	if (!ctx)
		return 0;
	const bool before = ctx->light, wanted = light != 0;
	if (before == wanted)
		return 1;
	ctx->light = wanted;
	if (!ctx->loaded || safely([&] { return ctx->change_engine(); }))
		return 1;
	ctx->light = before;
	return 0;
}

void esim_set_recordings(esim_handle_t *ctx, float share) {
	if (ctx)
		ctx->wishes.recordings = number(share, 0, 1);
}

void esim_set_turbo_sound(esim_handle_t *ctx, float loudness) {
	if (ctx)
		ctx->wishes.turbo_loud = number(loudness, 0, 1);
}

void esim_set_screamer(esim_handle_t *ctx, float loudness) {
	if (ctx)
		ctx->wishes.screamer = number(loudness, 0, 1);
}

void esim_set_tyre_sound(esim_handle_t *ctx, float loudness) {
	if (ctx)
		ctx->wishes.tyres_loud = number(loudness, 0, 1);
}

void esim_set_gear_sound(esim_handle_t *ctx, float loudness) {
	if (ctx)
		ctx->wishes.gears_loud = number(loudness, 0, 1);
}

void esim_set_wind_sound(esim_handle_t *ctx, float loudness) {
	if (ctx)
		ctx->wishes.wind_loud = number(loudness, 0, 1);
}

void esim_set_heard(esim_handle_t *ctx, float loudness) {
	if (ctx)
		ctx->wishes.heard = number(loudness, 0, 1);
}

void esim_set_tyre_slip(esim_handle_t *ctx, float slip) {
	if (ctx)
		ctx->wishes.slip = number(slip, 0, 4);
}

uint32_t esim_preset_count(void) {
	uint32_t count = 0;
	safely([&] { return count = uint32_t(ngen::preset_names().size()); });
	return count;
}

const char *esim_preset_name(uint32_t index) {
	return index < esim_preset_count() ? ngen::preset_names()[index].c_str() : nullptr;
}

const char *esim_preset_title(uint32_t index) {
	const char *title = nullptr;
	safely([&] { return index < esim_preset_count() && (title = ngen::preset_title(ngen::preset_names()[index])); });
	return title;
}

int esim_get_engine_info(esim_handle_t *ctx, esim_engine_info_t *out_info) {
	return ctx && out_info && ctx->loaded && safely([&] {
		ctx->take_curve();
		const ngen::EngineSpec &spec = ctx->spec;
		const ngen::DriveSpec &drive = ctx->train.engine.drive;
		esim_engine_info_t info{};
		info.idle_rpm = float(drive.idle_rpm);
		info.redline_rpm = float(drive.max_rpm);
		info.litres = float(spec.sold_litres());
		info.max_boost_bar = float(spec.turbo.boost_bar);
		info.car_mass_kg = float(ngen::car_mass_kg(spec.name));
		info.wheel_radius_m = float(drive.wheel_radius_m);
		info.cylinders = spec.cylinders();
		info.forward_gears = int32_t(drive.ratios.size());
		for (const ngen::DynoPoint &p : ngen::DynoBench(ctx->train.engine).constant_rpm()) {
			if (p.torque_nm > info.max_torque_nm)
				info.max_torque_nm = float(p.torque_nm), info.max_torque_rpm = float(p.rpm);
			if (p.power_hp > info.max_power_hp)
				info.max_power_hp = float(p.power_hp), info.max_power_rpm = float(p.rpm);
		}
		*out_info = info;
		return true;
	});
}

uint32_t esim_get_dyno(esim_handle_t *ctx, float *out_rpm, float *out_nm, uint32_t max_points) {
	uint32_t count = 0;
	safely([&] {
		if (!ctx || !ctx->loaded)
			return false;
		ctx->take_curve();
		for (const ngen::DynoPoint &p : ngen::DynoBench(ctx->train.engine).constant_rpm()) {
			if (count >= max_points)
				break;
			if (out_rpm)
				out_rpm[count] = float(p.rpm);
			if (out_nm)
				out_nm[count] = float(p.torque_nm);
			count++;
		}
		return true;
	});
	return count;
}

int esim_dyno_busy(esim_handle_t *ctx) {
	if (!ctx)
		return 0;
	std::lock_guard<std::mutex> inside(ctx->curve_door);
	// One that is done but not taken yet doesn't show in esim_get_dyno() either.
	return ctx->sweeping || ctx->has_curve;
}

int32_t esim_get_gear(esim_handle_t *ctx) {
	return ctx ? ctx->train.gearbox.place() : 0;
}

void esim_set_torque_mode(esim_handle_t *ctx, esim_torque_mode_t mode) {
	if (!ctx)
		return;
	ctx->mode = mode == ESIM_TORQUE_GUNKRIDE_PRESET ? ngen::TorqueMode::Preset : ngen::TorqueMode::Cfd;
	ctx->train.set_mode(ctx->mode);
}

void esim_reset_state(esim_handle_t *ctx, int cold_start) {
	if (!ctx)
		return;
	if (cold_start)
		ctx->train.engine.reset();
	else
		ctx->train.engine.settle();
	ctx->time_left = 0;
	ctx->wishes.set(ctx->train, ctx->controls);
	if (ctx->loaded)
		safely([&] { return ctx->change_engine(); });
}

void esim_set_controls(esim_handle_t *ctx, const esim_controls_t *controls) {
	if (!ctx || !controls)
		return;
	esim_controls_t c = *controls;
	c.throttle = number(c.throttle, 0, 1);
	c.brake = number(c.brake, 0, 1);
	c.clutch_pedal = number(c.clutch_pedal, 0, 1);
	c.clutch_kick = number(c.clutch_kick, 0, 1);
	c.seat_blend = number(c.seat_blend, 0, 1);
	c.car_speed_mps = number(c.car_speed_mps, -200, 200);
	c.road_load_nm = number(c.road_load_nm, -20000, 20000);
	c.condition = number(c.condition, 0, 1);
	c.radiator_damage = number(c.radiator_damage, 0, 1);
	c.extra_misfire = number(c.extra_misfire, 0, 1);
	c.gear = std::clamp(c.gear, -1, int32_t(ctx->train.gearbox.drive.ratios.size()));
	ctx->controls = c;
}

void esim_step_physics(esim_handle_t *ctx, float dt_sec) {
	if (ctx && dt_sec > 0 && std::isfinite(dt_sec))
		safely([&] {
			ctx->step(dt_sec);
			return true;
		});
}

void esim_render_audio(esim_handle_t *ctx, float *mono_out, int32_t frame_count) {
	if (ctx && mono_out && frame_count > 0)
		ctx->render(mono_out, frame_count);
}

void esim_render_audio_stereo(esim_handle_t *ctx, float *left_out, float *right_out, int32_t frame_count) {
	if (ctx && left_out && right_out && frame_count > 0)
		ctx->render(left_out, frame_count, right_out);
}

void esim_get_telemetry(esim_handle_t *ctx, esim_telemetry_t *out_tel) {
	if (!ctx || !out_tel)
		return;
	const ngen::CarEngine &e = ctx->train.engine;
	esim_telemetry_t t{};
	t.rpm = float(e.rpm());
	t.shaft_torque_nm = float(e.last_shaft_torque);
	t.wheel_torque_nm = float(ctx->train.wheel_nm);
	t.boost_bar = float(e.turbo.boost_bar);
	t.turbo_pressure_bar = float(e.turbo.pressure);
	t.manifold_kpa = float(e.manifold_kpa);
	t.afr = float(e.afr());
	t.air_gps = float(e.air);
	t.coolant_c = float(e.coolant_c);
	t.oil_c = float(e.oil_c);
	t.exhaust_c = float(e.exhaust_c);
	t.intercooler_c = float(e.intercooler.core_c);
	t.stalled = e.stalled;
	t.cranking = e.cranking;
	t.spark_on = e.spark_on;
	t.on_limiter = e.on_limiter;
	t.antilag_active = e.antilag_active;
	t.broken = ctx->broken;
	t.pop_flash = float(e.pop_flash);
	t.bov_flash = float(e.vent_flash);
	t.bov_chattering = e.vent_flash > 0 && e.vent_chatters;
	std::lock_guard<std::mutex> inside(ctx->snapshot_door);
	const live::TelemetrySnapshot &s = ctx->shown;
	t.cfd_torque_nm = s.torque_nm;
	t.crank_angle_deg = s.crank_deg;
	t.cylinder_count = uint32_t(s.cylinders.size());
	t.pipe_count = uint32_t(s.pipes.size());
	t.audio_loudness = s.loudness;
	*out_tel = t;
}

uint32_t esim_get_cylinders(esim_handle_t *ctx, esim_cyl_telemetry_t *out_cyls, uint32_t max_cyls) {
	if (!ctx || !out_cyls)
		return 0;
	std::lock_guard<std::mutex> inside(ctx->snapshot_door);
	const uint32_t count = std::min(max_cyls, uint32_t(ctx->shown.cylinders.size()));
	for (uint32_t i = 0; i < count; i++) {
		const live::CylinderState &c = ctx->shown.cylinders[i];
		out_cyls[i] = { c.crank_deg, c.piston, c.intake_lift, c.exhaust_lift, c.pressure_pa, c.temp_k, c.volume_m3, c.burnt, c.bang };
	}
	return count;
}

uint32_t esim_get_pipe_summaries(esim_handle_t *ctx, esim_pipe_summary_t *out_pipes, uint32_t max_pipes) {
	if (!ctx || !out_pipes)
		return 0;
	std::lock_guard<std::mutex> inside(ctx->snapshot_door);
	const live::TelemetrySnapshot &s = ctx->shown;
	const uint32_t count = std::min(max_pipes, uint32_t(s.pipes.size()));
	for (uint32_t i = 0; i < count; i++) {
		const live::PipeState &p = s.pipes[i];
		float pressure = 0, velocity = 0;
		for (uint32_t k = p.first_cell; k < p.first_cell + p.cells; k++) {
			pressure += s.pressure_pa[k];
			velocity += s.velocity_mps[k];
		}
		out_pipes[i] = { p.cells, p.length_m, p.area_m2, pressure / p.cells, velocity / p.cells, p.kind[0], p.kind[1], p.to[0], p.to[1] };
	}
	return count;
}

uint32_t esim_get_pipe_cells(esim_handle_t *ctx, uint32_t pipe_index, float *out_pressure_pa, float *out_velocity_mps, uint32_t max_cells) {
	if (!ctx)
		return 0;
	std::lock_guard<std::mutex> inside(ctx->snapshot_door);
	const live::TelemetrySnapshot &s = ctx->shown;
	if (pipe_index >= s.pipes.size())
		return 0;
	const live::PipeState &p = s.pipes[pipe_index];
	const uint32_t count = std::min(max_cells, p.cells);
	if (out_pressure_pa)
		std::copy_n(s.pressure_pa.begin() + p.first_cell, count, out_pressure_pa);
	if (out_velocity_mps)
		std::copy_n(s.velocity_mps.begin() + p.first_cell, count, out_velocity_mps);
	return count;
}

} // extern "C"
