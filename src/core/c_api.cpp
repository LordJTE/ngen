// The C side of Ngen, see include/ngen/engine_sim.h.
//
// One thread owns the handle: it loads, sets the controls and steps the physics. A second one may call
// esim_render_audio() at the same time, and never waits: new engines and snapshots change hands behind
// doors that the audio thread only tries. A third one sweeps the CFD dyno after a load.
#include "ngen/engine_sim.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "cfd_dyno.hpp"
#include "drivetrain.hpp"
#include "live_core.h"
#include "parallel.hpp"
#include "sound_feed.hpp"
#include "topology.hpp"

namespace {

// What the audio thread has to know, without a lock.
struct Wishes {
	std::atomic<float> rpm{ 900 }, gas{ 0 }, seat{ 0 }, boost_bar{ 0 }, warmth{ 0.8f }, condition{ 1 }, misfire{ 0 };
	std::atomic<bool> spark{ true }, running{ true }, cranking{ false }, antilag{ false };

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

	// --- The audio thread's side
	std::unique_ptr<live::Engine> playing;
	live::Controls now;
	float loud = 1;
	live::TelemetrySnapshot heard;

	// --- What changes hands
	Wishes wishes;
	std::atomic<bool> broken{ false };
	std::mutex engine_door;
	std::unique_ptr<live::Engine> coming, retired;
	bool has_coming = false;
	std::mutex snapshot_door;
	live::TelemetrySnapshot shown;

	// --- The dyno beside the game
	std::thread sweeper;
	std::atomic<bool> cancel{ false };
	std::mutex curve_door;
	ngen::CfdCurve curve;
	bool has_curve = false;

	void stop_sweep() {
		cancel = true;
		if (sweeper.joinable())
			sweeper.join();
		cancel = false;
	}

	// A fresh live engine for the audio thread, which picks it up at its next block.
	bool send_engine() {
		auto fresh = std::make_unique<live::Engine>();
		if (!fresh->load(ngen::make_recipe(spec), rate))
			return false;
		{
			// So that telemetry shows the new engine before its first sound.
			std::lock_guard<std::mutex> inside(snapshot_door);
			fresh->snapshot(shown);
		}
		std::unique_ptr<live::Engine> old, unused;
		std::lock_guard<std::mutex> inside(engine_door);
		old = std::move(retired);
		unused = std::move(coming);
		coming = std::move(fresh);
		has_coming = true;
		broken = false;
		return true;
	}

	bool use(ngen::EngineSpec wanted) {
		if (wanted.voice.top <= 0 && !ngen::calibrate(wanted))
			return false;
		stop_sweep();
		const ngen::EngineSpec before = std::move(spec);
		spec = std::move(wanted);
		if (!send_engine()) {
			spec = before;
			return false;
		}
		loaded = true;
		train = ngen::Powertrain(spec);
		train.set_mode(mode);
		time_left = 0;
		wishes.set(ngen::controls_from(train.engine, controls.seat_blend));
		{
			std::lock_guard<std::mutex> inside(curve_door);
			has_curve = false;
		}
		// Until this is done it drives with the preset's curve.
		sweeper = std::thread([this, tested = spec] {
			ngen::SweepOptions options;
			options.cancel = &cancel;
			ngen::CfdCurve found = ngen::run_cfd_sweep(tested, options);
			if (cancel || !found.ok())
				return;
			std::lock_guard<std::mutex> inside(curve_door);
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
			std::unique_ptr<live::Engine> old;
			std::lock_guard<std::mutex> inside(engine_door);
			old = std::move(retired);
		}
		if (broken && loaded)
			send_engine();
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
		// In neutral the brake is that of the dyno, which can hold any engine.
		in.load_nm = controls.road_load_nm + 1.5 * controls.brake * engine.strongest_nm();
		// A game that hung for a moment shouldn't make it hang longer.
		time_left = std::min(time_left + seconds, 0.25);
		while (time_left >= ngen::STEP_S - 1e-9) {
			time_left -= ngen::STEP_S;
			train.step(in);
		}
		wishes.set(ngen::controls_from(engine, controls.seat_blend));
	}

	void render(float *out, int frames) {
		const ngen::DenormalGuard guard;
		if (std::unique_lock<std::mutex> inside(engine_door, std::try_to_lock); inside && has_coming && !retired) {
			// The owner frees the old one. That could take too long here.
			retired = std::move(playing);
			playing = std::move(coming);
			has_coming = false;
			now = wishes.get();
		}
		if (!playing) {
			std::fill(out, out + frames, 0.0f);
			return;
		}
		ngen::play_towards(*playing, now, wishes.get(), out, frames, loud);
		if (playing->broken)
			broken = true;
		playing->snapshot(heard);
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

int esim_load_recipe(esim_handle_t *ctx, const char *recipe_utf8) {
	return ctx && recipe_utf8 && safely([&] {
		ngen::EngineSpec spec;
		std::string why;
		return ngen::spec_from_recipe(recipe_utf8, spec, why) && ctx->use(std::move(spec));
	});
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
	ctx->wishes.set(ngen::controls_from(ctx->train.engine, ctx->controls.seat_blend));
	if (ctx->loaded)
		safely([&] { return ctx->send_engine(); });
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
		out_cyls[i] = { c.crank_deg, c.piston, c.intake_lift, c.exhaust_lift, c.pressure_pa, c.temp_k, c.volume_m3, c.burnt };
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
