// Short recordings of how real things ring. None of them is an engine: the engine is simulated, and its
// bangs are played through these.
#pragma once
#include <cstddef>
#include <cstdint>

namespace ngen {

struct Recording {
	const int16_t *samples;
	size_t count;
	float loud; // What one step is worth.
	static constexpr float RATE = 32000;
};

extern const Recording PIPE_OPEN;  // A steel pipe, slapped with a hand.
extern const Recording PIPE_BOXED; // One that sounds more hollow, for behind a silencer.
extern const Recording STREET;     // A street in Boston, next to the sound that comes straight at you.
extern const Recording CABIN;      // The inside of a car.
extern const Recording GARAGE;     // Where cars are parked under a roof. Only its beginning, like the next one.
extern const Recording TUNNEL;     // An underground station, all tiles and concrete.

// Where the engine is heard, when it is played through recordings.
enum class Place { Street, Garage, Tunnel };

} // namespace ngen
