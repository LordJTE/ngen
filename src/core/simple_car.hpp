// Only as much of a car as the engine has to feel, for when there is no game around it.
#pragma once
#include <algorithm>
#include <cmath>

namespace ngen {

struct SimpleCar {
	double speed = 0, mass = 1300, grip = 1; // Metres per second and kilograms.
	double slip = 0; // How much of the grip the tyres use. Above 1 they slide.

	void weigh(double kilograms) {
		mass = kilograms;
		grip = std::clamp(1300 / mass, 0.6, 1.4);
	}
	// Reverse can't go in while it still rolls forwards, nor a forward gear while it rolls backwards.
	bool rolls_against(int gear) const { return gear < 0 ? speed > 1 : gear > 0 && speed < -1; }
	void roll(double wheel_nm, double radius, double brake, bool handbrake, double delta) {
		constexpr double AIR_DRAG = 0.42, ROLLING = 0.013, GRAVITY = 9.81;
		const double most = grip * mass * GRAVITY;
		slip = std::fabs(wheel_nm / radius) / most;
		if (std::fabs(speed) > 0.5)
			slip = std::max({ slip, brake * 1.02, handbrake ? 1.3 : 0.0 });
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
