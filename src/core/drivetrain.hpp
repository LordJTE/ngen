// The engine, turbo, clutch and gearbox that a car drives with, 120 times a second.
//
// Carried over from Gunkride's car scripts, sum by sum and with the same 64 bit numbers. Speeds are
// omega_rad_s here, in RADIANS per second. The live engine counts in degrees per second.
#pragma once
#include <cstdint>
#include <utility>
#include <vector>

#include "cfd_dyno.hpp"
#include "topology.hpp"

namespace ngen {

inline constexpr double TAU = 6.283185307179586;
inline constexpr double RPM_TO_RAD = TAU / 60, RAD_TO_RPM = 60 / TAU;
inline constexpr double AMBIENT_C = 22, KELVIN = 273.15;
inline constexpr double STEP_S = 1.0 / 120;

// Whose torque and breathing the 120 Hz engine uses.
enum class TorqueMode { Cfd, Preset };

// breathing.gd: how well an engine fills its cylinders at each speed, from the size of its parts.
class Breathing {
public:
	explicit Breathing(const EngineSpec &spec = {});
	double share(double rpm) const { return filling(rpm) / best_filling; }
	double filling(double rpm) const;

	double litres = 2, compression = 8, best_filling = 0.9;

private:
	std::vector<float> table;
};

// air_and_fuel.gd
namespace air_and_fuel {
inline constexpr double ATMOSPHERE = 101.3; // kPa
// Grams of air per second, for cylinders that fill for this share.
double air(double litres, double filling, double rpm, double manifold_kpa, double intake_c);
// Grams of air per gram of petrol.
double mixture(double gas, double boost_bar, bool antilag);
} // namespace air_and_fuel

// turbocharger.gd
class Turbocharger {
public:
	void fit(double full_air, double exhaust_c);
	void stop();
	void step(double air, double exhaust_c, double gas, double upgrade, bool antilag, double delta);
	double outlet_c(double bar) const;
	// One that hangs on a belt instead: always as fast as the crank says, but the crank has to turn it.
	bool belt() const { return has_turbo && kind != Charger::Turbo; }
	void step_belt(double rpm, double air, double gas, double upgrade, double delta);
	double belt_bar(double rpm, double upgrade) const;
	double belt_nm(double rpm, double air, double bar) const; // What it takes from the crank.

	Charger kind = Charger::Turbo;
	bool like_game = false; // Comes on all at once, exactly like Gunkride's.
	bool always = false; // It has no flap that lets it off the gas.
	double belt_full_rpm = 7000, belt_load_nm = 0;

	bool has_turbo = true, chatters = false;
	bool stalls = false, quiet = false; // Without a valve closed gas brakes the wheel. A quiet one lets the air back into the intake.
	int shafts = 1;
	double max_boost_bar = 1, shaft_inertia = 4.2e-5, full_shaft_rpm = 130000, taper = 0;
	double compressor_efficiency = 0.7, surplus = 1.6, bearing_drag = 0.05;

	double spin = 0;                    // 1 is full pressure without upgrades.
	double pressure = 0, boost_bar = 0; // Bar above the air outside, before and after the throttle.
	double vented = 0;                  // Above 0 in the step in which it let the air out.
	double wasted = 0;                  // How much gas rushes through its wastegate, 0 to about 1. Only for the sound.

private:
	double squeeze_power(double air, double bar) const;
	double full_air = 100, full_kelvin = 900;
	bool was_on_gas = false;
	double vent_wait = 0;
};

// intercooler.gd
class Intercooler {
public:
	void reset() { core_c = intake_c = AMBIENT_C; }
	void step(double air, double squeezed_c, double car_speed, double delta);
	double density() const;

	double heat_capacity = 3600, still_cooling = 45, wind_cooling = 11, takes_out = 0.72, full_power_c = 62, weakest = 0.84;
	double core_c = AMBIENT_C, intake_c = AMBIENT_C;
};

// engine.gd
class CarEngine {
public:
	explicit CarEngine(const EngineSpec &spec = {});

	void set_curve(CfdCurve measured); // Refits the turbo when the curve is in use.
	void set_mode(TorqueMode wanted);
	// True when the measured curve is really in use, and not still being worked out.
	bool uses_cfd() const { return mode == TorqueMode::Cfd && curve.ok(); }
	const CfdCurve &measured() const { return curve; }

	void reset(); // A cold start: idling, with the temperatures of a parked car.
	void warm_up(); // Idling, as hot as after a drive. For a dyno.
	void settle(); // Idles at once, but stays as hot as it was.
	void carry_on(const CarEngine &was); // See Powertrain.
	double rpm() const { return omega_rad_s * RAD_TO_RPM; }
	double temp_norm() const; // 0 cold, 0.78 warm, above 1 too hot.
	double torque(double throttle, double at_rpm) const; // What it could give, without changing anything.
	double take_petrol();     // Grams since it was last asked.
	double litres() const { return breathing.litres; }
	double afr() const { return air_and_fuel::mixture(throttle_pos, turbo.boost_bar, antilag_active); }
	// The speed that the live engine sounds at. Gunkride may drive an engine to other revs than those it
	// really has, and then goes by the share of them.
	double sound_rpm() const;
	double strongest_nm() const { return uses_cfd() ? curve.peak_nm() : drive.peak_torque_nm; }

	double step_automatic(double gas, double trans_omega, double gear_ratio, bool handbrake, double car_speed, double delta);
	double step_manual(double gas, double clutch_load, double car_speed, bool allow_crank, double delta);
	double step_locked(double gas, double shaft_omega, double car_speed, double delta);

	DriveSpec drive; // With the limits that belong to the mode.
	Turbocharger turbo;
	Intercooler intercooler;
	// Set from outside.
	double boost = 1, fuel_flow = 1, condition = 1, radiator_damage = 0, damage_misfire = 0;
	bool fuel_starving = false;
	bool ignition = true, antilag_allowed = true;
	bool starter = true; // Gunkride's starter works by itself. Off, it waits for the driver.

	double omega_rad_s = 105;
	bool stalled = false, cranking = false, spark_on = true, on_limiter = false, antilag_active = false;
	double manifold_kpa = 35, coolant_c = 68, oil_c = 65, exhaust_c = 320;
	double misfire_rate = 0, air = 0, opened = 0, throttle_pos = 0, last_shaft_torque = 0;
	double pop_flash = 0, vent_flash = 0;
	bool vent_chatters = false;
	// Goes up each time the turbo lets its air out, and how much of the pressure that was.
	unsigned vents = 0;
	double vented_share = 0;

private:
	double step_core(double gas, double external_load, double car_speed, bool allow_crank, double delta, bool locked = false);
	void push_air(double throttle, double car_speed, double delta);
	double filling_at(double at_rpm, double boost_share) const;
	void fit_turbo();
	double full_boost() const;
	double braking() const;
	double exhaust_at(double gas, double at_rpm) const;
	void update_pops(double cur_rpm, double delta);
	void update_heat(double indicated, double cur_rpm, double car_speed, double delta);
	double random();

	DriveSpec game_drive, own_drive;
	double own_idle = 900, own_redline = 7000;
	TorqueMode mode = TorqueMode::Cfd;
	Breathing breathing;
	CfdCurve curve;
	bool switched_off = false; // It was the key that stopped it, so only the starter wakes it.
	double limiter_timer = 0, starter_timer = 0, pop_cooldown = 0, unburnt = 0, petrol = 0;
	uint64_t luck = 88172645463325252ull;
};

// gearbox.gd
class Gearbox {
public:
	explicit Gearbox(const DriveSpec &spec = {}) : drive(spec) {}
	void shift(double speed, double max_rpm, double wheel_spin, double gas, double brake, double delta);
	double ratio() const;
	double engine_rpm(double wheel_spin, double idle_rpm) const;
	int place() const { return neutral ? 0 : reverse ? -1 : gear + 1; }
	void put_in(int new_place);

	DriveSpec drive;
	bool automatic = true, neutral = false, reverse = false;
	int gear = 0; // The first is 0.

private:
	void shift_to(int new_gear);
	double time_left = 0, on_limiter = 0;
};

// clutch.gd
class Clutch {
public:
	explicit Clutch(double strongest_nm = 620) : strongest(strongest_nm) {}
	void take_over(CarEngine &engine, const Gearbox &gearbox, double wheel_spin);
	// Turns the engine and returns what reaches the wheels. Pedal is 0 when let go.
	double turn(CarEngine &engine, const Gearbox &gearbox, double wheel_spin, double gas, double pedal, double kick, double car_speed, double delta);

	double strongest;
	double bite_time = 0.35, kick_time = 0.06, kick_push = 1.8, slip_rpm = 1500;
	int helped_gear = 2;
	bool forgiving = false;

private:
	bool slips_by_itself(const CarEngine &engine, const Gearbox &gearbox) const;
	double slip_share(const CarEngine &engine, const Gearbox &gearbox) const;
	double join(CarEngine &engine, const Gearbox &gearbox, double gas, double limit, double wheels, double ratio, double car_speed, double delta);
	double bite = 0, last_ratio = 0;
	bool holds = false;
};

// What the driver and the car around the engine do.
struct DriverInput {
	double throttle = 0, brake = 0, clutch = 0, kick = 0, car_speed = 0;
	double load_nm = 0;    // A dyno on the flywheel. Only works in neutral.
	double hold_nm = 0;    // The most that the brake of that dyno takes. It lets go at idle, so it never stalls the engine.
	int gear = 0;          // -1 reverse, 0 neutral. An automatic picks its own forward gear.
	bool automatic = false, handbrake = false;
};

// All of it together, in the order of car.gd.
class Powertrain {
public:
	explicit Powertrain(const EngineSpec &spec = {});
	void set_mode(TorqueMode wanted); // Use this one, because the gears differ too.
	void step(const DriverInput &input, double delta = STEP_S);
	// Goes on as fast and as hot as this one was. For the same engine with other parts.
	void carry_on(const Powertrain &old);

	CarEngine engine;
	Gearbox gearbox;
	Clutch clutch;
	double wheel_nm = 0;
};

struct DynoPoint {
	double rpm = 0, torque_nm = 0, power_kw = 0, power_hp = 0;
	double boost_bar = 0, manifold_kpa = 0, air_gps = 0, afr = 0, filling = 0;
};

class DynoBench {
public:
	explicit DynoBench(const CarEngine &tested) : engine(tested) {}
	// Holds the engine at each speed until the turbo has settled.
	std::vector<DynoPoint> constant_rpm(double throttle = 1) const;
	// Lets it pull a heavy roller up to the limiter, like a chassis dyno. The turbo lags here.
	std::vector<DynoPoint> inertia(double throttle = 1, double seconds = 8) const;
	// How heavy a roller is that takes about this long, engine included, in kg*m^2.
	double roller_for(double seconds) const;

private:
	double grid() const;
	double first_rpm() const;
	DynoPoint point(const CarEngine &now, double rpm, double nm) const;
	CarEngine engine;
};

} // namespace ngen
