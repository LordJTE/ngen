/* Which cars of a big world get their live sound. The sound is nearly all the work of a car: 20 of them would
   need several processor cores, while everything else about them needs next to nothing. So only those near the
   player are live, and the others play loops or nothing. All but the player's own have the light sound, which takes
   less than half the work. Only C++ from the standard library, so that a plugin can
   take this file along. The Godot node and the Unreal component both use it, always from the game's own thread. */
#ifndef NGEN_NEARBY_HPP
#define NGEN_NEARBY_HPP

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace ngen {

enum class LiveSound {
	Always, /* The car that the player drives. */
	Nearby, /* When it is near enough, and one of the nearest. */
	Never   /* It still drives, but only its loops are heard. */
};

struct NearbyCar {
	/* --- What the game says */
	LiveSound live = LiveSound::Always;
	float range = 40;   /* How far from the player it may be. In the unit of distance, whichever that is. */
	float distance = 0; /* From the player, now. */

	/* --- What comes out. The two loudnesses, 0 to 1, fade over into each other without a dip. */
	float live_loudness() const { return std::sin(part * 1.5707963f); }   /* For esim_set_heard(). */
	bool light() const { return live != LiveSound::Always; } /* For esim_set_light(). */
	float loops_loudness() const { return std::cos(part * 1.5707963f); }
	/* Whether anybody has to call esim_render_audio(). A bit longer than it is heard, so that the engine
	   has noticed that it is silent before that ends. */
	bool plays() const { return part > 0 || since_heard < 0.3f; }

	/* Once in each step of the game. */
	void fade(float seconds) {
		constexpr float FADE_S = 0.5f;
		part = std::clamp(part + (chosen ? seconds : -seconds) / FADE_S, 0.0f, 1.0f);
		since_heard = part > 0 ? 0 : since_heard + seconds;
	}

private:
	friend class NearbyCars;
	bool chosen = false, fresh = true;
	float part = 0, since_heard = 1;
};

/* All the cars of one world. */
class NearbyCars {
public:
	int most = 6; /* So many live ones at once, the player's own among them. That one is live even at 0. */

	void add(NearbyCar *car) {
		if (std::find(cars.begin(), cars.end(), car) != cars.end())
			return;
		cars.push_back(car);
		car->fresh = true;
		chosen_at = NEVER;
	}
	void remove(NearbyCar *car) {
		cars.erase(std::remove(cars.begin(), cars.end(), car), cars.end());
		chosen_at = NEVER;
	}
	bool empty() const { return cars.empty(); }

	/* Every car may call this in every step. The first one does the work, for all that call it in the same moment. */
	void choose(uint64_t moment) {
		if (moment == chosen_at)
			return;
		chosen_at = moment;
		int left = most;
		wanting.clear();
		for (NearbyCar *car : cars) {
			/* One that is live already stays a bit longer, or two cars side by side would take turns. */
			const bool near_enough = car->distance <= car->range * (car->chosen ? 1.15f : 1.0f);
			if (car->live == LiveSound::Always)
				left--;
			else if (car->live == LiveSound::Nearby && near_enough)
				wanting.push_back(car);
		}
		const auto far = [](const NearbyCar *car) { return car->distance * (car->chosen ? 0.85f : 1.0f); };
		std::sort(wanting.begin(), wanting.end(), [&](const NearbyCar *a, const NearbyCar *b) { return far(a) < far(b); });
		wanting.resize(std::min(wanting.size(), size_t(std::max(left, 0))));
		for (NearbyCar *car : cars) {
			car->chosen = car->live == LiveSound::Always || std::find(wanting.begin(), wanting.end(), car) != wanting.end();
			/* A new one doesn't fade in. It was there all along, only the game didn't show it yet. */
			if (car->fresh)
				car->part = car->chosen ? 1.0f : 0.0f;
			car->fresh = false;
		}
	}

private:
	static constexpr uint64_t NEVER = ~uint64_t(0);
	std::vector<NearbyCar *> cars, wanting;
	uint64_t chosen_at = NEVER;
};

} // namespace ngen

#endif /* NGEN_NEARBY_HPP */
