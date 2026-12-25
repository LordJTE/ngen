// The rest of the car, beside the engine: the teeth of the gearbox and the axle, the thud of a new gear, the
// tyres on the road, and the wind. Like TurboSound it hears nothing of the engine and never changes it.
#pragma once
#include <array>
#include <cstdint>

#include "drivetrain.hpp"

namespace ngen {

// What the drivetrain and the road say about it, 120 times a second.
struct CarState {
	float speed = 0;       // Metres per second.
	float wheel_turns = 0; // Of the driven wheels in a second.
	float ratio = 0;       // Turns of the engine for one of the wheels in this gear, 0 without one.
	float pull = 0;        // What goes through the gears: 1 is all that the clutch holds, below 0 the engine brakes.
	float slip = 0;        // How much of the grip the tyres use. Above 1 they slide.
	float seat = 0;
	int place = 0;         // -1 reverse, 0 neutral.
	bool racing = false;   // Straight teeth, which are stronger and far louder.
};
CarState car_state_from(const Powertrain &train, float speed, float slip, float seat);

class CarSound {
public:
	static constexpr float USUAL = 0.6f;
	// How loud the wind is, 0 to 1. Apart from the rest, and off until somebody asks for it.
	float wind = 0;
	// Adds it to what the engine plays. Loud is for all but the wind, and goes from 0 to 1. With right, out is
	// the left ear.
	void add(const CarState &wanted, float loud, float rate, float *out, int count, float *right = nullptr);

private:
	struct Low {
		float now = 0;
		float pass(float in, float part) { return now += part * (in - now); }
	};
	// Something that is hit, and rings for a moment.
	struct Ring {
		float a = 0, b = 0;
		float pass(float hit, float hz, float seconds, float rate);
	};
	// What one ear hears of the road and the wind.
	struct Ear {
		Low road_low, road_high, deep_low, deep_high, wind_low, wind_high, wind_top, gust, skid_low, skid_high;
		float squeal = 0, wander = 0;
	};
	uint64_t luck = 0x8C3F92E1D5B7A64Bull;
	std::array<Ear, 2> ears;
	std::array<Ring, 6> metal;
	float speed = 0, turns = 0, pull = 0, slip = 0, seat = 0, loud_now = 0, wind_now = 0, mesh = 0; // They follow evenly.
	float axle_at = 0, gear_at = 0, shaft_at = 0;
	float hit = 0, hit_loud = 0, second_hit = 0, second_in = -1, rest = 0;
	int place = 0, last_way = 0;
	bool started = false;
	float noise(); // -1 to 1.
	float road(Ear &ear, float rate, float squeal_hz);
};

} // namespace ngen
