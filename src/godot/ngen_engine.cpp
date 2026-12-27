#include "ngen_engine.hpp"

#include <algorithm>
#include <vector>

#include <godot_cpp/classes/audio_server.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/vehicle_wheel3d.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/godot.hpp>

using namespace godot;

// --- Sound

Ref<AudioStreamPlayback> NgenStream::_instantiate_playback() const {
	Ref<NgenPlayback> fresh;
	fresh.instantiate();
	fresh->sim = sim;
	fresh->rate = rate;
	return fresh;
}

void NgenPlayback::_start(double) {
	playing = true;
	begin_resample();
}

// On the audio thread.
int32_t NgenPlayback::_mix_resampled(AudioFrame *out, int32_t frames) {
	float mono[512];
	for (int32_t done = 0; done < frames;) {
		const int32_t count = std::min<int32_t>(512, frames - done);
		if (sim && playing)
			esim_render_audio(sim.get(), mono, count);
		else
			std::fill(mono, mono + count, 0.0f);
		for (int32_t i = 0; i < count; i++)
			out[done + i].left = out[done + i].right = mono[i];
		done += count;
	}
	return frames;
}

// --- The node

// All that are in the game now.
static ngen::NearbyCars all_cars;

NgenEngine::NgenEngine() {
	// A loud thing that can be heard far away.
	set_unit_size(12);
	set_max_polyphony(1);
	nearby.distance = 1e9f; // Until it is known.
}

void NgenEngine::_ready() {
	const float rate = std::clamp(float(AudioServer::get_singleton()->get_mix_rate()), 16000.0f, 192000.0f);
	sim = NgenSim(esim_create(rate), esim_destroy);
	ERR_FAIL_COND_MSG(!sim, "Ngen: can't start");
	set_recordings(recordings);
	set_turbo_sound(turbo_sound);
	set_screamer(screamer);
	set_tyre_sound(tyre_sound);
	set_gear_sound(gear_sound);
	set_wind_sound(wind_sound);
	set_place(place);
	set_sound(sound);
	nearby.live = ngen::LiveSound(std::clamp(live_sound, 0, 2));
	esim_set_light(sim.get(), nearby.light());
	set_preset(preset);
	Ref<NgenStream> stream;
	stream.instantiate();
	stream->sim = sim;
	stream->rate = rate;
	set_stream(stream);
	// The others wait for the first step, because a game may add a car first and then put it in its place.
	if (live_sound == 0)
		choose_sound(0);
	set_physics_process(true);
}

// It may be taken out of the scene and put back.
void NgenEngine::_enter_tree() {
	nearby.live = ngen::LiveSound(std::clamp(live_sound, 0, 2));
	all_cars.add(&nearby);
	if (sim && sounding)
		play();
}

void NgenEngine::_exit_tree() {
	all_cars.remove(&nearby);
	stop();
}

// Near the player it plays live. Further away it only drives, and leaves the sound to its loops.
void NgenEngine::choose_sound(double delta) {
	nearby.live = ngen::LiveSound(std::clamp(live_sound, 0, 2));
	nearby.range = float(live_distance);
	const Camera3D *camera = get_viewport()->get_camera_3d();
	nearby.distance = camera ? float(camera->get_global_position().distance_to(get_global_position())) : 1e9f;
	all_cars.choose(Engine::get_singleton()->get_physics_frames());
	nearby.fade(float(delta));
	esim_set_light(sim.get(), nearby.light());
	esim_set_heard(sim.get(), nearby.live_loudness());
	if (nearby.plays() != sounding) {
		sounding = !sounding;
		sounding ? play() : stop();
	}
}

void NgenEngine::set_most_live(int cars) {
	all_cars.most = std::max(cars, 0);
}

int NgenEngine::get_most_live() {
	return all_cars.most;
}

void NgenEngine::_physics_process(double delta) {
	if (!sim)
		return;
	VehicleBody3D *car = drives_vehicle ? Object::cast_to<VehicleBody3D>(get_parent()) : nullptr;
	if (car) // Its front is where its Z points.
		speed = car->get_linear_velocity().dot(car->get_global_transform().basis.get_column(2).normalized());
	esim_controls_t c{};
	c.throttle = float(throttle);
	c.clutch_pedal = float(clutch);
	c.seat_blend = float(in_cabin);
	c.car_speed_mps = float(speed);
	c.gear = gear;
	// In neutral the brake is that of a dyno, and the one of a car doesn't touch the engine.
	c.brake = car && gear == 0 ? 0 : float(brake);
	c.automatic = automatic;
	c.ignition_on = ignition;
	c.starter = starter;
	c.antilag = antilag;
	c.handbrake = handbrake;
	c.condition = float(condition);
	esim_set_controls(sim.get(), &c);
	esim_set_tyre_slip(sim.get(), float(tyre_slip));
	esim_step_physics(sim.get(), float(delta));
	esim_get_telemetry(sim.get(), &now);
	in_gear = esim_get_gear(sim.get());
	choose_sound(delta);
	if (car)
		drive(car);
}

// The body gives every driven wheel the whole engine_force, so each one gets its share here.
void NgenEngine::drive(VehicleBody3D *car) {
	int driven = 0;
	double radius = 0;
	tyre_slip = 0; // Heard at the next step.
	for (int i = 0; i < car->get_child_count(); i++) {
		VehicleWheel3D *wheel = Object::cast_to<VehicleWheel3D>(car->get_child(i));
		if (!wheel)
			continue;
		if (wheel->is_used_as_traction()) {
			driven++;
			radius += wheel->get_radius();
		}
		// Godot says which part of the force the road could hold: 1 until the tyre slides.
		if (const double held = wheel->get_skidinfo(); wheel->is_in_contact() && held < 1)
			tyre_slip = std::max(tyre_slip, 1 / std::max(held, 0.25));
	}
	if (driven)
		car->set_engine_force(now.wheel_torque_nm / (radius / driven) / driven);
}

void NgenEngine::set_preset(const String &name) {
	preset = name;
	if (sim)
		ERR_FAIL_COND_MSG(!esim_load_preset(sim.get(), name.utf8().get_data()), "Ngen: there is no engine called " + name);
}

void NgenEngine::set_sound(int which) {
	sound = std::clamp(which, 0, 2);
	if (sim)
		esim_set_sound(sim.get(), esim_sound_t(sound));
}

void NgenEngine::set_recordings(double share) {
	recordings = std::clamp(share, 0.0, 1.0);
	if (sim)
		esim_set_recordings(sim.get(), float(recordings));
}

void NgenEngine::set_turbo_sound(double loudness) {
	turbo_sound = std::clamp(loudness, 0.0, 1.0);
	if (sim)
		esim_set_turbo_sound(sim.get(), float(turbo_sound));
}

void NgenEngine::set_screamer(double loudness) {
	screamer = std::clamp(loudness, 0.0, 1.0);
	if (sim)
		esim_set_screamer(sim.get(), float(screamer));
}

void NgenEngine::set_place(int where) {
	place = std::clamp(where, 0, 2);
	if (sim)
		esim_set_place(sim.get(), esim_place_t(place));
}

void NgenEngine::set_tyre_sound(double loudness) {
	tyre_sound = std::clamp(loudness, 0.0, 1.0);
	if (sim)
		esim_set_tyre_sound(sim.get(), float(tyre_sound));
}

void NgenEngine::set_gear_sound(double loudness) {
	gear_sound = std::clamp(loudness, 0.0, 1.0);
	if (sim)
		esim_set_gear_sound(sim.get(), float(gear_sound));
}

void NgenEngine::set_wind_sound(double loudness) {
	wind_sound = std::clamp(loudness, 0.0, 1.0);
	if (sim)
		esim_set_wind_sound(sim.get(), float(wind_sound));
}

bool NgenEngine::load_json(const String &json) {
	return sim && esim_load_json(sim.get(), json.utf8().get_data());
}

bool NgenEngine::tune_json(const String &json) {
	return sim && esim_tune_json(sim.get(), json.utf8().get_data());
}

String NgenEngine::get_json() const {
	if (!sim)
		return "";
	std::vector<char> text(esim_get_json(sim.get(), nullptr, 0) + 1);
	esim_get_json(sim.get(), text.data(), uint32_t(text.size()));
	return String::utf8(text.data());
}

Dictionary NgenEngine::get_presets() {
	Dictionary all;
	for (uint32_t i = 0; i < esim_preset_count(); i++)
		all[String(esim_preset_name(i))] = String(esim_preset_title(i));
	return all;
}

Dictionary NgenEngine::get_info() const {
	Dictionary to;
	esim_engine_info_t info;
	if (!sim || !esim_get_engine_info(sim.get(), &info))
		return to;
	to["idle_rpm"] = info.idle_rpm;
	to["redline_rpm"] = info.redline_rpm;
	to["litres"] = info.litres;
	to["max_boost_bar"] = info.max_boost_bar;
	to["max_torque_nm"] = info.max_torque_nm;
	to["max_torque_rpm"] = info.max_torque_rpm;
	to["max_power_hp"] = info.max_power_hp;
	to["max_power_rpm"] = info.max_power_rpm;
	to["car_mass_kg"] = info.car_mass_kg;
	to["cylinders"] = info.cylinders;
	to["forward_gears"] = info.forward_gears;
	return to;
}

PackedVector2Array NgenEngine::get_dyno() const {
	PackedVector2Array to;
	float rpm[128], nm[128];
	const uint32_t count = sim ? esim_get_dyno(sim.get(), rpm, nm, 128) : 0;
	for (uint32_t i = 0; i < count; i++)
		to.push_back(Vector2(rpm[i], nm[i]));
	return to;
}

Array NgenEngine::get_cylinders() const {
	Array to;
	esim_cyl_telemetry_t all[32];
	const uint32_t count = sim ? esim_get_cylinders(sim.get(), all, 32) : 0;
	for (uint32_t i = 0; i < count; i++) {
		Dictionary one;
		one["crank_deg"] = all[i].crank_deg;
		one["piston"] = all[i].piston_norm;
		one["intake_lift"] = all[i].intake_lift;
		one["exhaust_lift"] = all[i].exhaust_lift;
		one["pressure_bar"] = all[i].pressure_pa / 1e5f;
		one["bang"] = all[i].bang;
		to.push_back(one);
	}
	return to;
}

void NgenEngine::restart(bool cold) {
	if (sim)
		esim_reset_state(sim.get(), cold);
}

void NgenEngine::_bind_methods() {
	ClassDB::bind_static_method("NgenEngine", D_METHOD("get_presets"), &NgenEngine::get_presets);
	ClassDB::bind_method(D_METHOD("load_json", "json"), &NgenEngine::load_json);
	ClassDB::bind_method(D_METHOD("tune_json", "json"), &NgenEngine::tune_json);
	ClassDB::bind_method(D_METHOD("get_json"), &NgenEngine::get_json);
	ClassDB::bind_method(D_METHOD("get_info"), &NgenEngine::get_info);
	ClassDB::bind_method(D_METHOD("get_dyno"), &NgenEngine::get_dyno);
	ClassDB::bind_method(D_METHOD("get_cylinders"), &NgenEngine::get_cylinders);
	ClassDB::bind_method(D_METHOD("restart", "cold"), &NgenEngine::restart, DEFVAL(false));
	ClassDB::bind_static_method("NgenEngine", D_METHOD("set_most_live", "cars"), &NgenEngine::set_most_live);
	ClassDB::bind_static_method("NgenEngine", D_METHOD("get_most_live"), &NgenEngine::get_most_live);

	String names;
	for (uint32_t i = 0; i < esim_preset_count(); i++)
		names += (i ? "," : "") + String(esim_preset_name(i));
#define NGEN_BIND(NAME, ...) \
	ClassDB::bind_method(D_METHOD("set_" #NAME, "value"), &NgenEngine::set_##NAME); \
	ClassDB::bind_method(D_METHOD("get_" #NAME), &NgenEngine::get_##NAME); \
	ADD_PROPERTY(PropertyInfo(__VA_ARGS__), "set_" #NAME, "get_" #NAME);
#define NGEN_SHARE(NAME) NGEN_BIND(NAME, Variant::FLOAT, #NAME, PROPERTY_HINT_RANGE, "0,1,0.01")
	ADD_GROUP("Engine", "");
	NGEN_BIND(preset, Variant::STRING, "preset", PROPERTY_HINT_ENUM, names)
	NGEN_BIND(sound, Variant::INT, "sound", PROPERTY_HINT_ENUM, "Gunkride,Realistic,Real recordings")
	NGEN_BIND(place, Variant::INT, "place", PROPERTY_HINT_ENUM, "Street,Parking garage,Tunnel")
	NGEN_SHARE(recordings)
	NGEN_SHARE(turbo_sound)
	NGEN_SHARE(screamer)
	NGEN_SHARE(tyre_sound)
	NGEN_SHARE(gear_sound)
	NGEN_SHARE(wind_sound)
	NGEN_BIND(drives_vehicle, Variant::BOOL, "drives_vehicle")
	ADD_GROUP("Many cars", "");
	NGEN_BIND(live_sound, Variant::INT, "live_sound", PROPERTY_HINT_ENUM, "Always,Near the player,Never")
	NGEN_BIND(live_distance, Variant::FLOAT, "live_distance", PROPERTY_HINT_RANGE, "0,300,1,or_greater,suffix:m")
	ADD_GROUP("Driver", "");
	NGEN_SHARE(throttle)
	NGEN_SHARE(brake)
	NGEN_SHARE(clutch)
	NGEN_BIND(gear, Variant::INT, "gear", PROPERTY_HINT_RANGE, "-1,8")
	NGEN_BIND(automatic, Variant::BOOL, "automatic")
	NGEN_BIND(handbrake, Variant::BOOL, "handbrake")
	NGEN_BIND(ignition, Variant::BOOL, "ignition")
	NGEN_BIND(starter, Variant::BOOL, "starter")
	NGEN_BIND(antilag, Variant::BOOL, "antilag")
	NGEN_SHARE(in_cabin)
	NGEN_SHARE(condition)
	NGEN_BIND(speed, Variant::FLOAT, "speed", PROPERTY_HINT_NONE, "suffix:m/s", PROPERTY_USAGE_NONE)
	NGEN_BIND(tyre_slip, Variant::FLOAT, "tyre_slip", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE)
#undef NGEN_SHARE
#undef NGEN_BIND
#define NGEN_READ(NAME, GET, TYPE) \
	ClassDB::bind_method(D_METHOD(#GET), &NgenEngine::GET); \
	ADD_PROPERTY(PropertyInfo(Variant::TYPE, #NAME, PROPERTY_HINT_NONE, "", PROPERTY_USAGE_NONE), "", #GET);
	NGEN_READ(rpm, get_rpm, FLOAT)
	NGEN_READ(wheel_torque, get_wheel_torque, FLOAT)
	NGEN_READ(torque, get_torque, FLOAT)
	NGEN_READ(boost, get_boost, FLOAT)
	NGEN_READ(coolant, get_coolant, FLOAT)
	NGEN_READ(afr, get_afr, FLOAT)
	NGEN_READ(exhaust_flash, get_exhaust_flash, FLOAT)
	NGEN_READ(stalled, is_stalled, BOOL)
	NGEN_READ(current_gear, get_current_gear, INT)
	NGEN_READ(live_loudness, get_live_loudness, FLOAT)
	NGEN_READ(player_distance, get_player_distance, FLOAT)
#undef NGEN_READ
}

// --- The library

static void start(ModuleInitializationLevel level) {
	if (level != MODULE_INITIALIZATION_LEVEL_SCENE)
		return;
	GDREGISTER_INTERNAL_CLASS(NgenStream);
	GDREGISTER_INTERNAL_CLASS(NgenPlayback);
	GDREGISTER_RUNTIME_CLASS(NgenEngine); // Silent in the editor.
}

static void stop(ModuleInitializationLevel) {}

extern "C" GDExtensionBool GDE_EXPORT ngen_godot_init(GDExtensionInterfaceGetProcAddress get, GDExtensionClassLibraryPtr library, GDExtensionInitialization *to) {
	GDExtensionBinding::InitObject init(get, library, to);
	init.register_initializer(start);
	init.register_terminator(stop);
	init.set_minimum_library_initialization_level(MODULE_INITIALIZATION_LEVEL_SCENE);
	return init.init();
}
