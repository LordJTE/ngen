// Only as much of a car as the engine has to feel, for when there is no game around it.
#pragma once
#include <algorithm>
#include <cmath>

namespace ngen {

struct SimpleCar {
	double speed = 0, mass = 1300, grip = 1; // Metres per second and kilograms.

	void weigh(double kilograms) {
		mass = kilograms;
		grip = std::clamp(1300 / mass, 0.6, 1.4);
	}
	void roll(double wheel_nm, double radius, double brake, bool handbrake, double delta) {
		constexpr double AIR_DRAG = 0.42, ROLLING = 0.013, GRAVITY = 9.81;
		const double most = grip * mass * GRAVITY;
		const double push = std::clamp(wheel_nm / radius, -most, most);
		const double way = speed > 0 ? 1 : speed < 0 ? -1 : 0;
		const double against = AIR_DRAG * speed * speed * way;
		const double before = speed;
		speed += (push - against) / mass * delta;
		// Brakes and tyres stop it, but never push it back.
		const double hold = (ROLLING + (handbrake ? 0.6 : 0.0) + brake * 1.0) * GRAVITY * delta;
		if (std::fabs(speed) <= hold && (before == 0 || std::fabs(push) < hold / delta * mass))
			speed = 0;
		else
			speed -= std::copysign(std::min(hold, std::fabs(speed)), speed);
	}
};

} // namespace ngen
