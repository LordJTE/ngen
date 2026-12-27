// The turbo or supercharger, beside the engine: the whine of one on a belt, or the whistle of its shaft, the air that it lets out when the gas closes, and
// the flutter of a turbo without a valve for that. It feels the bangs of the engine, but never changes it.
#pragma once
#include <cstdint>

#include "drivetrain.hpp"

namespace ngen {

// What the drivetrain says about it, 120 times a second.
struct TurboState {
	float spin = 0;        // 1 is what full pressure needs.
	float full_hz = 0;     // How often the shaft turns in a second then.
	float bar = 0;         // The most pressure that it makes, 0 without a turbo.
	float gas = 0, seat = 0;
	uint32_t vents = 0;    // Goes up each time it lets air out.
	float vented = 0;      // How much of the pressure there was then.
	bool chatters = false, quiet = false; // Quiet when the air goes back into the intake.
	int shafts = 1;
	Charger kind = Charger::Turbo;
	float load = 0;        // Share of that pressure that it makes just now.
	float wasted = 0;      // How much gas rushes out of its wastegate.
	float screamer = 0;    // How loud that is when it goes straight out through a pipe of its own, 0 to 1.
};
TurboState turbo_state_from(const CarEngine &engine, float seat);

// What the engine did to the wheels in each sample. Only the realistic sounds know it.
struct TurboBeats {
	const float *wheel = nullptr;  // How much harder than usual the gas pushes the hot one: 0 is as usual, -1 not at all.
	const float *breath = nullptr; // How much air the cold one takes in, where 1 is about the most.
	int count = 0;
};

class TurboSound {
public:
	static constexpr float USUAL = 0.6f;
	// Adds it to what the engine plays. Loud goes from 0 to 1. With right, out is the left ear.
	void add(const TurboState &wanted, float loud, float rate, float *out, int count, float *right = nullptr, const TurboBeats &beats = {});
	// After a while in which nobody heard it. What it let out meanwhile is long gone.
	void wake(uint32_t its_vents) { *this = TurboSound(), vents = its_vents; }

private:
	// Lets through what is around one pitch.
	struct Band {
		float a = 0, b = 0;
		float pass(float in, float hz, float narrow, float rate);
	};
	uint64_t luck = 0x2545F4914F6CDD1Dull;
	float spin = 0, seat = 0, loud_now = 0, turn = 0, drift = 0;
	float left = 0, open = 0, beat = 0, pace = 1; // Of the air that is still to come out.
	float vented = 0, age = 0, held = 1, puff_loud = 1, blown = 0, blow = 0, waver = 0; // Of the flutter.
	bool chatters = false;
	uint32_t vents = 0;
	float turn_2 = 0, drift_2 = 0; // Of the second one.
	float sway = 0; // How far the last bangs have sped up the shaft.
	Band gulp, mouth;
	Band rush, air, throat, deep, middle, sharp;
	float wasted = 0, flicker = 0, screamer = 0; // Of the screamer pipe.
	float load = 0, wobble = 0;
	float blower(const TurboState &wanted, float rate, float hiss); // One on a belt.
	float noise(); // -1 to 1.
};

} // namespace ngen
