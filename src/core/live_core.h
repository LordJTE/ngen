// One engine that runs while the game does. It has no Godot in it, so it can be tested by itself.
//
// This is tools/engine_sounds/engine_sim.c with bigger cells and a driver: the revs and the gas may
// change at any moment. Around it are the ringing metal and the road, as in make_sounds.py.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "pipe_gas.hpp"

namespace live {

// What the driver does, for the next stretch of sound.
struct Controls {
	float rpm = 900;
	float gas = 0;        // 0 to 1
	bool spark = true;    // false while the limiter or a gear change cuts it
	bool running = true;  // false when it stalled or is a wreck
	float seat = 0;       // 0 behind the car, 1 in the driver's seat
	// From the engine that the car drives with. Without it the turbo is worked out here.
	bool has_sim = false;
	float boost_bar = 0;  // Above the air outside.
	float warmth = 0.8f;  // 0 cold, 0.8 warm, 1 too hot
	float condition = 1;  // Share of its power that is left after crashes.
	float misfire = 0;    // Share of the bangs that fail.
	bool cranking = false; // The starter turns it.
	bool antilag = false; // It fires late, into the exhaust, to keep the turbo spinning.
	// Of a turbo whose wheels are in the pipes, see Wheel. Below 0 they are worked out from the boost.
	float spin = -1;      // 1 is what full pressure needs.
	float wasted = 0;     // How far its wastegate is open, 0 to about 1.
};

struct Pipe {
	int n = 0;
	float dx = 0, area = 0, wall = 0, rub = 0, soak = 0;
	char kind[2] = {};
	int to[2] = {};
	int first = 0; // Where its cells start in the lists of PipeGas.
	std::vector<float> wide; // Only of a horn: its area between its cells, n + 1 of them. Others are straight.
	std::vector<float> was;  // Also of a horn: room for its cells before the step.
	int wool_from = 0;       // Also of a horn: the first cell with wool around it.
	float at_end(int side) const { return wide.empty() ? area : wide[side ? size_t(n) : 0]; }
};
struct Volume { float litres = 0, mass = 0, energy = 0, wall = 0, walls = 0, dm = 0, de = 0, push = 0; bool fixed = false; int under = -1; float dead = 0; };
struct Cylinder {
	float at = 0, strength = 1, mass = 0, energy = 0, fresh = 0, heat = 0, start = 0, length = 60, burnt = 0;
	float bang = 1; // How well its last charge burns: about 1, and near 0 when it misfired. Only for looking at.
	float dm = 0, de = 0, df = 0, p = 0, knock = 0;
	int64_t cycle = -1;
	bool lit = false;
	float full = 1;   // Its strength with all of the fuel, for listen().
	int from = -1;    // The room that its ports open to, in a two stroke without pipes for that.
	float came = 0;   // Kilograms per second that just came through them.
};
struct Gap {
	int a = 0, b = 0;
	float closed = 0, open = 0;
	float gas = -1, area = 0; // How far it is open, and the pedal that this is for.
	bool reed = false;        // Opened by the gas, and not by the pedal.
};
// The hot wheel of a turbo, between the exhaust of the cylinders and the pipe to the back. Only the realistic sounds have it.
struct Wheel {
	int a = 0, b = 0;
	float throat = 0, gate = 0; // How much it lets through, and its wastegate with it. Square metres.
};
// Its cold wheel, which takes air out of one room and pushes it into another. Pulses go through it both ways.
struct Blower {
	int from = -1, to = -1;
	float litres = 0, full = 1; // Of the pipes and the cooler behind it, and kilograms per second at the most.
	float flow = 0, steady = 0, push = 0, spin = 0, wasted = 0, open = 0;
};
struct Mouth { float q = 0, u = 0, last = 0, press = 0, density = 1, near = 0, far = 0, area = 0, gain = 0, slow = 0, wide = 0; };

// A lot of small bells that ring together.
struct Bells {
	std::vector<float> a1, a2, gain, y1, y2;
	void add(float rate, float tone, float fade, float loud);
	float ring(float hit);
};

// Follows how loud something is to the ear, over about a third of a second.
struct Ear {
	float last_in = 0, high = 0, power = 0;
	float hear(float sound, float pass, float slow);
};

// --- Telemetry ---------------------------------------------------------------------------------
// Everything below is only read out of the gas after it moved. None of it feeds back into the sound.

struct CylinderState {
	float crank_deg = 0;      // 0 to 720, where 0 is the firing top dead centre. A two stroke only gets to 360.
	float piston = 0;         // 0 at the bottom, 1 at the top.
	float intake_lift = 0, exhaust_lift = 0; // 0 to 1
	float pressure_pa = 0, temp_k = 0, volume_m3 = 0, burnt = 0;
	float bang = 1;           // How well its last charge burns: about 1, and near 0 when it misfired.
};
struct PipeState {
	uint32_t first_cell = 0, cells = 0; // Where its cells are in the lists of the snapshot.
	float length_m = 0, area_m2 = 0;
	char kind[2] = {};
	int to[2] = {};
};
struct TelemetrySnapshot {
	float crank_deg = 0;      // Of the whole cycle, 0 to 720. A rotary turns its shaft three times in it.
	float omega_deg_s = 0;    // Of the shaft, in degrees per second! Not the radians of the drivetrain.
	float gas = 0;
	float torque_nm = 0;      // Of the gas on the pistons, evened out over about 0.08 s.
	float loudness = 0;
	int bangs = 0;
	bool broken = false;
	std::vector<CylinderState> cylinders;
	std::vector<PipeState> pipes;
	std::vector<float> pressure_pa, velocity_mps; // Of all cells of all pipes.
	// Makes room, so that filling it in on the audio thread asks for no memory.
	void reserve();
};
// The sums that a dyno adds up after every single sample.
struct Probe {
	double angle_deg = 0;     // Keeps counting past 720.
	float torque_nm = 0;      // Of the gas on the pistons, right now. No friction in it.
	float intake_kg_s = 0;    // Through all intake valves, into the cylinders.
	float exhaust_kg_s = 0;   // Through all exhaust valves, out of them.
	float peak_pa = 0;        // Highest pressure in any cylinder now.
};

// The sources of the sound by themselves, before anything mixes them. For a voice other than sample().
struct Sources {
	float exhaust = 0, intake = 0;  // Pascal at one metre, without the hiss.
	float speed = 0;                // Of the gas in the ends of the exhaust, metres per second.
	float shared = 0, click = 0;    // What hits the block, and valves that land.
	float starter = 0;              // How fast it turns the crank just now, about 1. 0 is off.
	float omega = 0, gas = 0;       // Degrees per second, and the pedal after its lag.
	float driven = 0;               // How hard the gas turns the hot wheel of a turbo right now. 1 is about the most.
	float drawn = 0;                // What its cold wheel breathes right now. 1 is about the most.
};

class Engine {
public:
	// Reads a recipe from tools/engine_sounds/recipes.py. False when it makes no sense.
	// Fine is for the light voice at half the usual rate: smaller cells than are safe for every engine that somebody
	// may think up, or the pipes would swallow the notes around 1000 Hz.
	bool load(const std::string &recipe, float rate, bool fine = false);
	void play(const Controls &wanted, float *out, int count);
	// True when the sums went wrong. It has to be loaded again then.
	bool broken = false;
	// The parts by themselves, for tuning.
	float loudest = 0, swinging = 0;
	int bangs = 0;

	void snapshot(TelemetrySnapshot &to) const;
	Probe probe() const;

	// Moves the gas on like play(), but gives the sources instead of a sound. Use one or the other.
	void listen(const Controls &wanted, Sources &to);
	// Pascal of the noise that the rounding of all these sums leaves above a few hundred hertz, see quiet.hpp.
	void rounding(float &exhaust, float &intake) const;
	int cylinder_count() const { return int(cylinders.size()); }
	float knock_of(int cylinder) const { return cylinders[size_t(cylinder)].knock; }
	float idle_rpm() const { return idle / turns; }
	float redline_rpm() const { return redline / turns; }

private:
	float rate = 48000, dt = 0;
	float bore = 0, stroke = 0, rod = 1.6f, ratio = 9;
	float ivo = 340, ivc = 590, evo = 130, evc = 380, intake = 6, exhaust = 5;
	// Turns of the crank in these sums for each turn of the real shaft. A rotary takes three turns for what
	// pistons do in two, so its crank here goes at two thirds of the speed. Only play() and listen() know.
	float turns = 1;
	float snap = 0; // How quickly the valves let everything through. 0 is as in Gunkride.
	float rough = 0.05f, rough_off = 0.14f, missed_off = 0.05f, rush = 0.2f, hiss = 0.05f;
	float metal = 0.3f, walls = 0.22f, clicks = 0.07f, rasp = 0.25f, trim = 1;
	float idle = 900, redline = 7000, boost_from = 2200, boost_full = 3600, pops = 0, top = 1;
	bool diesel = false;
	bool two_stroke = false; // It fires at every top, and its valves count from 0 to 360.
	int pop_at = -1;

	std::vector<Pipe> pipes;
	PipeGas pipe_gas;
	std::vector<Volume> volumes;
	std::vector<Cylinder> cylinders;
	std::vector<Gap> gaps;
	std::vector<Wheel> wheels;
	Blower blower;
	float driven = 0;
	std::vector<Mouth> mouths;
	std::vector<char> breathes_in; // For listen(): which mouths belong to the intake.
	float coast = 0, shut = 0;     // Also for listen(): share of the fuel that is cut when it coasts, and how far that is now.

	double angle = 0; // Of the crank, in degrees.
	// omega is in DEGREES per second here (rpm * 6). The drivetrain counts in radians per second.
	float omega = 0, gas = 0, spool = 0, swing = 0, torque_mean = 0, rush_now = 0, fuel = 0, glow = 0, bang = 0, bang_left = 0, bang_lasts = 1;
	float swept = 0, clear = 0, crank = 0, conrod = 0, piston = 0, inertia = 0.2f;
	uint64_t luck = 88172645463325252ull;

	Bells block, pipe_steel, valves;
	std::vector<Bells> own;
	Ear ear_air, ear_block, ear_steel, ear_valves, ear_all;
	std::vector<float> delay;
	size_t delay_at = 0;
	float band_low = 0, band_high = 0, rumble = 0, low_in = 0, low_out = 0, low_in2 = 0, low_out2 = 0, dull[3] = {}, mean = 0, seat_low = 0, rasp_power = 0;
	float click = 0, fade_in = 0, steep_at = 1, starter = 0;

	float follow_crank = 0, follow_rush = 0, loud_rush = 0, cools = 1; // See get_ready().

	// In engine_step.cpp.
	float random();
	float six();
	float bell();
	void bells(Bells &to, int notes, float low, float high, float lasts, float dark);
	static float valve(float at, float from, float to, float snap);
	void get_ready();
	float since_bang(const Cylinder &c) const; // Degrees since it was at the top before its bang.
	void move_horn(Pipe &pipe);
	void move_turbo(const Controls &wanted);
	// Without air it leaves out what only sample() hears.
	void step(const Controls &wanted, float *air, float &knock_shared);
	float sample(const Controls &wanted);
};

} // namespace live
