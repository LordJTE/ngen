// A car engine as one node for Godot 4. It is an AudioStreamPlayer3D that makes its own sound, and when
// it sits in a VehicleBody3D it drives that too. Everything goes through include/ngen/engine_sim.h. It can be set up
// without any script: all of it is in the inspector, and ngen_editor.* lets one listen to it there.
#pragma once
#include <memory>

#include <godot_cpp/classes/audio_stream.hpp>
#include <godot_cpp/classes/audio_stream_playback_resampled.hpp>
#include <godot_cpp/classes/audio_frame.hpp>
#include <godot_cpp/classes/audio_stream_player3d.hpp>
#include <godot_cpp/classes/json.hpp>
#include <godot_cpp/classes/vehicle_body3d.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>

#include "ngen/engine_sim.h"
#include "ngen/nearby.hpp"
#include "ngen_plan.hpp"

namespace godot {

// The project setting for how many cars may play live at once.
inline constexpr const char *NGEN_MOST_LIVE = "audio/ngen/most_live_cars";

// The node, its stream and what plays on the audio thread all hold it, so it goes away with the last one.
using NgenSim = std::shared_ptr<esim_handle>;

class NgenStream : public AudioStream {
	GDCLASS(NgenStream, AudioStream)

public:
	NgenSim sim;
	float rate = 48000;
	Ref<AudioStreamPlayback> _instantiate_playback() const override;
	String _get_stream_name() const override { return "Ngen engine"; }
	double _get_length() const override { return 0; }
	bool _is_monophonic() const override { return true; }

protected:
	static void _bind_methods() {}
};

class NgenPlayback : public AudioStreamPlaybackResampled {
	GDCLASS(NgenPlayback, AudioStreamPlaybackResampled)

public:
	NgenSim sim;
	float rate = 48000;
	void _start(double) override;
	void _stop() override { playing = false; }
	bool _is_playing() const override { return playing; }
	int32_t _mix_resampled(AudioFrame *out, int32_t frames) override;
	float _get_stream_sampling_rate() const override { return rate; }

protected:
	static void _bind_methods() {}

private:
	bool playing = false;
};

class NgenEngine : public AudioStreamPlayer3D {
	GDCLASS(NgenEngine, AudioStreamPlayer3D)

public:
	NgenEngine();
	void _ready() override;
	void _enter_tree() override;
	void _exit_tree() override;
	void _physics_process(double delta) override;

	PackedStringArray _get_configuration_warnings() const override;

	static Dictionary get_presets();
	bool load_json(const String &json);
	bool tune_json(const String &json);
	String get_json() const;
	Dictionary get_info() const;
	PackedVector2Array get_dyno() const;
	Array get_cylinders() const;
	void restart(bool cold);
	static void set_most_live(int cars);
	static int get_most_live();

	enum Source { PRESET, OWN, FILE };
	void set_engine_source(int which);
	int get_engine_source() const { return engine_source; }
	void set_preset(const String &name);
	String get_preset() const { return preset; }
	void set_own_engine(const Ref<NgenPlan> &plan);
	Ref<NgenPlan> get_own_engine() const { return own_engine; }
	void set_engine_file(const Ref<JSON> &file);
	Ref<JSON> get_engine_file() const { return engine_file; }
	// The engine and sounds that are picked here, for the node itself and for listening in the editor.
	bool load_into(esim_handle *to) const;
	void sound_into(esim_handle *to) const;
	void set_drives_vehicle(bool on);
	bool get_drives_vehicle() const { return drives_vehicle; }
	void set_player_drives(bool on);
	bool get_player_drives() const { return player_drives; }
	void set_sound(int which);
	int get_sound() const { return sound; }
	void set_turbo_sound(double loudness);
	double get_turbo_sound() const { return turbo_sound; }
	void set_screamer(double loudness);
	double get_screamer() const { return screamer; }
	void set_recordings(double share);
	double get_recordings() const { return recordings; }
	void set_place(int where);
	int get_place() const { return place; }
	void set_tyre_sound(double loudness);
	double get_tyre_sound() const { return tyre_sound; }
	void set_gear_sound(double loudness);
	double get_gear_sound() const { return gear_sound; }
	void set_wind_sound(double loudness);
	double get_wind_sound() const { return wind_sound; }

#define NGEN_WISH(TYPE, NAME, VALUE) \
	TYPE NAME = VALUE; \
	void set_##NAME(TYPE v) { NAME = v; } \
	TYPE get_##NAME() const { return NAME; }
	NGEN_WISH(double, steering_angle, 32)
	NGEN_WISH(double, brake_strength, 1)
	NGEN_WISH(double, handbrake_slide, 0.55)
	NGEN_WISH(NodePath, exhaust_flame, NodePath())
	NGEN_WISH(StringName, gas_action, StringName())
	NGEN_WISH(StringName, brake_action, StringName())
	NGEN_WISH(StringName, left_action, StringName())
	NGEN_WISH(StringName, right_action, StringName())
	NGEN_WISH(StringName, handbrake_action, StringName())
	NGEN_WISH(StringName, gear_up_action, StringName())
	NGEN_WISH(StringName, gear_down_action, StringName())
	NGEN_WISH(StringName, automatic_action, StringName())
	NGEN_WISH(double, throttle, 0)
	NGEN_WISH(double, brake, 0)
	NGEN_WISH(double, clutch, 0)
	NGEN_WISH(int, gear, 0)
	NGEN_WISH(bool, automatic, true)
	NGEN_WISH(bool, handbrake, false)
	NGEN_WISH(bool, ignition, true)
	NGEN_WISH(bool, starter, false)
	NGEN_WISH(bool, antilag, false)
	NGEN_WISH(double, in_cabin, 0)
	NGEN_WISH(double, condition, 1)
	NGEN_WISH(double, speed, 0)
	NGEN_WISH(double, tyre_slip, 0)
	NGEN_WISH(int, live_sound, 0)
	NGEN_WISH(double, live_distance, 40)
#undef NGEN_WISH

	double get_rpm() const { return now.rpm; }
	double get_wheel_torque() const { return now.wheel_torque_nm; }
	double get_torque() const { return now.shaft_torque_nm; }
	double get_boost() const { return now.boost_bar; }
	double get_coolant() const { return now.coolant_c; }
	double get_afr() const { return now.afr; }
	double get_exhaust_flash() const { return now.pop_flash; }
	bool is_stalled() const { return now.stalled != 0; }
	int get_current_gear() const { return in_gear; }
	double get_live_loudness() const { return nearby.live_loudness(); }
	double get_player_distance() const { return nearby.distance; }

protected:
	static void _bind_methods();
	void _validate_property(PropertyInfo &property) const;

private:
	bool load_now();
	void player(VehicleBody3D *car, double delta);
	bool tapped(int which, bool down);
	void drive(VehicleBody3D *car);
	bool drives_vehicle = true, player_drives = false;
	// What the player's keys need from one step to the next.
	bool forwards = true;
	int hand_gear = 1;
	uint32_t held = 0;
	double grip_lost = 1; // What the handbrake multiplied the grip of the back wheels with.
	int engine_source = PRESET;
	Ref<NgenPlan> own_engine;
	Ref<JSON> engine_file;
	void choose_sound(double delta);
	ngen::NearbyCar nearby;
	bool sounding = false; // Whether it plays at all, live.
	NgenSim sim;
	esim_telemetry_t now{};
	String preset = "subaru_impreza_wrx";
	int sound = ESIM_SOUND_REALISTIC;
	int place = ESIM_PLACE_STREET;
	double recordings = 1, turbo_sound = 0.6, screamer = 0, tyre_sound = 0.6, gear_sound = 0.6, wind_sound = 0;
	int in_gear = 0;
};

} // namespace godot
