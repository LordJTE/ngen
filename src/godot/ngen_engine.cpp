#include "ngen_engine.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <vector>

#include <godot_cpp/classes/audio_server.hpp>
#include <godot_cpp/classes/camera3d.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/input.hpp>
#include <godot_cpp/classes/input_map.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/vehicle_wheel3d.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/godot.hpp>

#include "ngen_editor.hpp"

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

static bool in_editor() {
	return Engine::get_singleton()->is_editor_hint();
}

void NgenEngine::_ready() {
	if (in_editor()) { // It stands still and is silent there. The inspector has a sound of its own.
		set_physics_process(false);
		return;
	}
	const float rate = std::clamp(float(AudioServer::get_singleton()->get_mix_rate()), 16000.0f, 192000.0f);
	sim = NgenSim(esim_create(rate), esim_destroy);
	ERR_FAIL_COND_MSG(!sim, "Ngen: can't start");
	sound_into(sim.get());
	nearby.live = ngen::LiveSound(std::clamp(live_sound, 0, 2));
	esim_set_light(sim.get(), nearby.light()); // Before any engine, so that the right sound is made at once.
	load_now();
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
	if (in_editor())
		return;
	// From the project's settings, until a script says something else.
	static const bool first = [] {
		all_cars.most = std::max(int(ProjectSettings::get_singleton()->get_setting(NGEN_MOST_LIVE, all_cars.most)), 0);
		return true;
	}();
	(void)first;
	nearby.live = ngen::LiveSound(std::clamp(live_sound, 0, 2));
	all_cars.add(&nearby);
	if (sim && sounding)
		play();
}

void NgenEngine::_exit_tree() {
	if (in_editor())
		return;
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
	if (car && player_drives)
		player(car, delta);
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
	if (Node *flame = exhaust_flame.is_empty() ? nullptr : get_node_or_null(exhaust_flame)) {
		const bool burns = now.pop_flash > 0.2f;
		flame->set(flame->is_class("GPUParticles3D") || flame->is_class("CPUParticles3D") ? "emitting" : "visible", burns);
	}
}

// Whether a key that is only looked at when it goes down did so now.
bool NgenEngine::tapped(int which, bool down) {
	const uint32_t bit = 1u << which;
	const bool fresh = down && !(held & bit);
	held = down ? held | bit : held & ~bit;
	return fresh;
}

// A whole driver, for people who don't want to write a script. Each pedal and button is an action of the project's
// Input Map, or one of the usual keys where none is picked.
void NgenEngine::player(VehicleBody3D *car, double delta) {
	Input *input = Input::get_singleton();
	const TypedArray<int> pads = input->get_connected_joypads();
	const int pad = pads.is_empty() ? -1 : int(pads[0]);
	auto named = [](const StringName &action) { return !String(action).is_empty() && InputMap::get_singleton()->has_action(action); };
	auto pull = [&](const StringName &action, Key arrow, Key letter, JoyAxis axis, double way) {
		if (named(action))
			return double(input->get_action_strength(action));
		if (input->is_physical_key_pressed(arrow) || input->is_physical_key_pressed(letter))
			return 1.0;
		const double pushed = pad < 0 ? 0 : input->get_joy_axis(pad, axis) * way;
		return pushed < 0.1 ? 0 : std::min((pushed - 0.1) / 0.9, 1.0);
	};
	auto down = [&](const StringName &action, Key key, JoyButton button) {
		return named(action) ? input->is_action_pressed(action) : input->is_physical_key_pressed(key) || (pad >= 0 && input->is_joy_button_pressed(pad, button));
	};
	const double up = pull(gas_action, KEY_UP, KEY_W, JOY_AXIS_TRIGGER_RIGHT, 1), slower = pull(brake_action, KEY_DOWN, KEY_S, JOY_AXIS_TRIGGER_LEFT, 1);
	const double side = pull(left_action, KEY_LEFT, KEY_A, JOY_AXIS_LEFT_X, -1) - pull(right_action, KEY_RIGHT, KEY_D, JOY_AXIS_LEFT_X, 1);
	const int shift = int(tapped(0, down(gear_up_action, KEY_E, JOY_BUTTON_RIGHT_SHOULDER))) - int(tapped(1, down(gear_down_action, KEY_Q, JOY_BUTTON_LEFT_SHOULDER)));
	if (tapped(2, down(automatic_action, KEY_F, JOY_BUTTON_Y)) || (shift && automatic)) {
		automatic = !automatic;
		hand_gear = in_gear > 0 ? in_gear : shift > 0 ? 0 : 1; // Up from reverse is first.
	}
	if (shift) {
		esim_engine_info_t info{};
		esim_get_engine_info(sim.get(), &info);
		hand_gear = std::clamp(hand_gear + shift, -1, std::max(int(info.forward_gears), 1));
	}
	const bool slow = std::fabs(speed) < 1.5;
	// With the automatic the brake pedal also reverses, as in most games.
	if (slow && slower > 0.1 && up < 0.1)
		forwards = false;
	else if (slow && up > 0.1)
		forwards = true;
	gear = automatic ? (forwards ? 1 : -1) : hand_gear;
	const bool backwards = automatic && !forwards;
	throttle = backwards ? slower : up;
	brake = backwards ? up : slower;
	clutch = 0;
	handbrake = down(handbrake_action, KEY_SPACE, JOY_BUTTON_A);
	starter = now.stalled && throttle > 0.1; // The gas starts it again.

	// About right for a car of 1250 kg, and the same for others.
	const double strength = 32 * brake_strength * car->get_mass() / 1250;
	const double pedal = slow && up + slower < 0.05 ? std::max(brake * strength, 0.2 * strength) : brake * strength;
	const double grip = handbrake ? 1 - std::clamp(handbrake_slide, 0.0, 0.95) : 1;
	for (int i = 0; i < car->get_child_count(); i++) {
		VehicleWheel3D *wheel = Object::cast_to<VehicleWheel3D>(car->get_child(i));
		if (!wheel)
			continue;
		const bool back = !wheel->is_used_as_steering();
		wheel->set_brake(pedal + (back && handbrake ? strength : 0));
		if (back && grip != grip_lost)
			wheel->set_friction_slip(wheel->get_friction_slip() * grip / grip_lost);
	}
	grip_lost = grip;
	// Less steering at speed. Keys are only on or off, so it moves there smoothly.
	const double wanted = side * Math::deg_to_rad(steering_angle) / (1 + std::fabs(speed) * 0.045);
	car->set_steering(Math::move_toward(double(car->get_steering()), wanted, delta * 1.8));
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

bool NgenEngine::load_into(esim_handle *to) const {
	if (engine_source == OWN) {
		if (own_engine.is_null())
			return false;
		if (own_engine->is_built())
			return esim_load_json(to, own_engine->get_built().utf8().get_data());
		return esim_load_plan(to, own_engine->get_choices().utf8().get_data());
	}
	if (engine_source == FILE)
		return engine_file.is_valid() && esim_load_json(to, JSON::stringify(engine_file->get_data(), "", true, true).utf8().get_data());
	return esim_load_preset(to, preset.utf8().get_data());
}

void NgenEngine::sound_into(esim_handle *to) const {
	esim_set_recordings(to, float(recordings));
	esim_set_turbo_sound(to, float(turbo_sound));
	esim_set_screamer(to, float(screamer));
	esim_set_tyre_sound(to, float(tyre_sound));
	esim_set_gear_sound(to, float(gear_sound));
	esim_set_wind_sound(to, float(wind_sound));
	esim_set_place(to, esim_place_t(place));
	esim_set_sound(to, esim_sound_t(sound));
}

bool NgenEngine::load_now() {
	if (!sim)
		return false;
	if (engine_source == OWN && own_engine.is_valid() && !own_engine->is_built())
		WARN_PRINT("Ngen: this engine isn't built, so it takes a moment now. Press BUILD in the inspector.");
	const bool fine = load_into(sim.get());
	ERR_FAIL_COND_V_MSG(!fine, false, engine_source == PRESET ? "Ngen: there is no engine called " + preset : String("Ngen: can't load this engine"));
	return true;
}

void NgenEngine::set_engine_source(int which) {
	engine_source = std::clamp(which, 0, 2);
	if (engine_source == OWN && own_engine.is_null() && is_node_ready())
		own_engine.instantiate(); // One to start from.
	load_now();
	notify_property_list_changed();
	update_configuration_warnings();
}

void NgenEngine::set_preset(const String &name) {
	preset = name;
	if (engine_source == PRESET)
		load_now();
}

void NgenEngine::set_own_engine(const Ref<NgenPlan> &plan) {
	own_engine = plan;
	if (engine_source == OWN && plan.is_valid())
		load_now();
	update_configuration_warnings();
}

void NgenEngine::set_engine_file(const Ref<JSON> &file) {
	engine_file = file;
	if (engine_source == FILE && file.is_valid())
		load_now();
	update_configuration_warnings();
}

void NgenEngine::set_drives_vehicle(bool on) {
	drives_vehicle = on;
	notify_property_list_changed();
	update_configuration_warnings();
}

void NgenEngine::set_player_drives(bool on) {
	player_drives = on;
	notify_property_list_changed();
	update_configuration_warnings();
}

// The yellow triangle in the scene, for what people would otherwise search for a long time.
PackedStringArray NgenEngine::_get_configuration_warnings() const {
	PackedStringArray all;
	if (engine_source == OWN && own_engine.is_null())
		all.push_back("There is no engine yet. Click the empty box beside Own Engine, and pick New NgenPlan.");
	else if (engine_source == OWN && !own_engine->is_built())
		all.push_back("Your engine isn't built. Press BUILD in the inspector, or the game has to do it each time it starts.");
	if (engine_source == FILE && engine_file.is_null())
		all.push_back("Pick an Engine File: Studio makes one with Copy as engine file in its Parts tab.");
	if (!drives_vehicle)
		return all;
	const VehicleBody3D *car = Object::cast_to<VehicleBody3D>(get_parent());
	if (!car) {
		all.push_back(player_drives ? "Put it under a VehicleBody3D, or nothing moves. addons/ngen/car has one that is ready." : "It only drives a car when it is right under a VehicleBody3D. For another kind of car, turn off Drives Vehicle.");
		return all;
	}
	int wheels = 0, driven = 0, steering = 0;
	double front = 0, back = 0;
	for (int i = 0; i < car->get_child_count(); i++)
		if (const VehicleWheel3D *wheel = Object::cast_to<VehicleWheel3D>(car->get_child(i))) {
			wheels++, driven += wheel->is_used_as_traction(), steering += wheel->is_used_as_steering();
			(wheel->is_used_as_steering() ? front : back) += wheel->get_position().z;
		}
	if (!wheels)
		all.push_back("The car has no wheels. Add a VehicleWheel3D for each one, right under the VehicleBody3D.");
	else if (!driven)
		all.push_back("No wheel is driven. Turn on Use As Traction on two or four of them.");
	if (wheels && !steering && player_drives)
		all.push_back("No wheel steers. Turn on Use As Steering on the front ones.");
	if (steering && steering < wheels && front / steering < back / (wheels - steering))
		all.push_back("The front wheels are on the -Z side, so the car would drive backwards. Its front has to be on the +Z side: the blue arrow.");
	return all;
}

// Only what does something is shown, and nothing that this node does by itself.
void NgenEngine::_validate_property(PropertyInfo &property) const {
	const String name = property.name;
	auto only = [&](std::initializer_list<const char *> which, bool fits) {
		for (const char *one : which)
			if (name == one && !fits)
				property.usage &= ~PROPERTY_USAGE_EDITOR;
	};
	only({ "stream", "playing", "autoplay", "stream_paused", "max_polyphony", "playback_type", "pitch_scale" }, false);
	if (name == "stream")
		property.usage = PROPERTY_USAGE_NONE;
	only({ "preset" }, engine_source == PRESET);
	only({ "own_engine" }, engine_source == OWN);
	only({ "engine_file" }, engine_source == FILE);
	only({ "place", "recordings" }, sound == ESIM_SOUND_RECORDED);
	only({ "player_drives" }, drives_vehicle);
	const bool player = drives_vehicle && player_drives;
	only({ "steering_angle", "brake_strength", "handbrake_slide", "gas_action", "brake_action", "left_action", "right_action", "handbrake_action", "gear_up_action", "gear_down_action", "automatic_action" }, player);
	only({ "throttle", "brake", "clutch", "gear", "handbrake", "starter" }, !player);
	only({ "live_distance" }, live_sound == 1);
}

void NgenEngine::set_sound(int which) {
	sound = std::clamp(which, 0, 2);
	if (sim)
		esim_set_sound(sim.get(), esim_sound_t(sound));
	notify_property_list_changed();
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

	// PROPERTY_HINT_INPUT_NAME, which is a list of the project's actions. The interface of 4.3 doesn't have it yet.
	const PropertyHint INPUT_NAME = PropertyHint(43);
	String names;
	for (uint32_t i = 0; i < esim_preset_count(); i++)
		names += (i ? "," : "") + String(esim_preset_name(i));
#define NGEN_BIND(NAME, ...) \
	ClassDB::bind_method(D_METHOD("set_" #NAME, "value"), &NgenEngine::set_##NAME); \
	ClassDB::bind_method(D_METHOD("get_" #NAME), &NgenEngine::get_##NAME); \
	ADD_PROPERTY(PropertyInfo(__VA_ARGS__), "set_" #NAME, "get_" #NAME);
#define NGEN_SHARE(NAME) NGEN_BIND(NAME, Variant::FLOAT, #NAME, PROPERTY_HINT_RANGE, "0,1,0.01")
	// Without a group, so that what everybody needs is in sight at once.
	NGEN_BIND(engine_source, Variant::INT, "engine_source", PROPERTY_HINT_ENUM, "One of the built in,My own,An engine file")
	NGEN_BIND(preset, Variant::STRING, "preset", PROPERTY_HINT_ENUM, names)
	NGEN_BIND(own_engine, Variant::OBJECT, "own_engine", PROPERTY_HINT_RESOURCE_TYPE, "NgenPlan")
	NGEN_BIND(engine_file, Variant::OBJECT, "engine_file", PROPERTY_HINT_RESOURCE_TYPE, "JSON")
	NGEN_BIND(drives_vehicle, Variant::BOOL, "drives_vehicle")
	NGEN_BIND(player_drives, Variant::BOOL, "player_drives")
	NGEN_BIND(exhaust_flame, Variant::NODE_PATH, "exhaust_flame", PROPERTY_HINT_NODE_PATH_VALID_TYPES, "Node3D")
	ADD_GROUP("Sound", "");
	NGEN_BIND(sound, Variant::INT, "sound", PROPERTY_HINT_ENUM, "Gunkride,Realistic,Real recordings")
	NGEN_BIND(place, Variant::INT, "place", PROPERTY_HINT_ENUM, "Street,Parking garage,Tunnel")
	NGEN_SHARE(recordings)
	NGEN_SHARE(turbo_sound)
	NGEN_SHARE(screamer)
	NGEN_SHARE(tyre_sound)
	NGEN_SHARE(gear_sound)
	NGEN_SHARE(wind_sound)
	ADD_GROUP("Player", "");
	NGEN_BIND(steering_angle, Variant::FLOAT, "steering_angle", PROPERTY_HINT_RANGE, "5,60,1,suffix:\u00b0")
	NGEN_BIND(brake_strength, Variant::FLOAT, "brake_strength", PROPERTY_HINT_RANGE, "0,3,0.05,suffix:x")
	NGEN_SHARE(handbrake_slide)
	ADD_SUBGROUP("Keys", "");
#define NGEN_KEY(NAME) NGEN_BIND(NAME, Variant::STRING_NAME, #NAME, INPUT_NAME, "loose_mode")
	NGEN_KEY(gas_action)
	NGEN_KEY(brake_action)
	NGEN_KEY(left_action)
	NGEN_KEY(right_action)
	NGEN_KEY(handbrake_action)
	NGEN_KEY(gear_up_action)
	NGEN_KEY(gear_down_action)
	NGEN_KEY(automatic_action)
#undef NGEN_KEY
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
	if (level == MODULE_INITIALIZATION_LEVEL_EDITOR)
		start_ngen_editor();
	if (level != MODULE_INITIALIZATION_LEVEL_SCENE)
		return;
	GDREGISTER_INTERNAL_CLASS(NgenStream);
	GDREGISTER_INTERNAL_CLASS(NgenPlayback);
	GDREGISTER_CLASS(NgenPlan);
	GDREGISTER_CLASS(NgenEngine);
}

static void stop(ModuleInitializationLevel level) {
	if (level == MODULE_INITIALIZATION_LEVEL_EDITOR)
		stop_ngen_editor();
}

extern "C" GDExtensionBool GDE_EXPORT ngen_godot_init(GDExtensionInterfaceGetProcAddress get, GDExtensionClassLibraryPtr library, GDExtensionInitialization *to) {
	GDExtensionBinding::InitObject init(get, library, to);
	init.register_initializer(start);
	init.register_terminator(stop);
	init.set_minimum_library_initialization_level(MODULE_INITIALIZATION_LEVEL_SCENE);
	return init.init();
}
