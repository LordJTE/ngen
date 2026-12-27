#include "drivetrain.hpp"

#include <algorithm>
#include <cmath>

namespace ngen {

// --- GDScript's own sums -----------------------------------------------------------------------

static double lerp(double a, double b, double t) {
	return a + (b - a) * t;
}
static double inverse_lerp(double a, double b, double x) {
	return (x - a) / (b - a);
}
static double smoothstep(double a, double b, double x) {
	const double t = std::clamp((x - a) / (b - a), 0.0, 1.0);
	return t * t * (3 - 2 * t);
}
static double move_toward(double from, double to, double step) {
	return std::fabs(to - from) <= step ? to : from + (to > from ? step : -step);
}

// --- Breathing ---------------------------------------------------------------------------------

static constexpr double RPM_STEP = 100, FASTEST_RPM = 20000;

Breathing::Breathing(const EngineSpec &spec) {
	constexpr double SOUND_IN = 350, SOUND_OUT = 620, CHOKES_AT = 0.72, CHOKE_BEND = 4;
	constexpr double PUSHED_BACK = 0.009, RAMMED_IN = 0.003, RAM_WIDTH = 0.28;
	compression = spec.block.compression;
	const double piston = TAU / 8 * spec.block.bore * spec.block.bore;
	litres = piston * spec.block.stroke * spec.cylinders() * 1000 * spec.turns() * (spec.block.two_stroke ? 2 : 1);
	const double into = piston / (spec.valves.intake_cm2 * 1e-4 * spec.drive.valve_flow);
	const double out = piston / (spec.valves.exhaust_cm2 * 1e-4 * spec.drive.valve_flow);
	const double overlap = spec.drive.cam_overlap;
	auto choke = [&](double mach) { return std::pow(1 + std::pow(mach / CHOKES_AT, CHOKE_BEND), -1 / CHOKE_BEND); };
	best_filling = 0;
	for (int i = 0; i <= int(FASTEST_RPM / RPM_STEP); i++) {
		const double rpm = i * RPM_STEP, speed_share = rpm / spec.drive.cam_peak_rpm;
		const double piston_speed = 2 * spec.block.stroke * rpm * spec.turns() / 60;
		const double slow = std::max(0.0, 1 - speed_share), off = (speed_share - 1) / RAM_WIDTH;
		double filled = 1 - PUSHED_BACK * overlap * slow * slow + RAMMED_IN * overlap * std::exp(-off * off);
		filled *= choke(into * piston_speed / SOUND_IN) * choke(out * piston_speed / SOUND_OUT);
		table.push_back(float(filled));
		best_filling = std::max(best_filling, filled);
	}
}

double Breathing::filling(double rpm) const {
	const double place = std::clamp(rpm / RPM_STEP, 0.0, table.size() - 1.001);
	const size_t i = size_t(place);
	return lerp(table[i], table[i + 1], place - double(i));
}

// --- Air and petrol ----------------------------------------------------------------------------

double air_and_fuel::air(double litres, double filling, double rpm, double manifold_kpa, double intake_c) {
	return litres * rpm / 120 * filling * manifold_kpa * 1000 / (287 * (intake_c + KELVIN));
}

double air_and_fuel::mixture(double gas, double boost_bar, bool antilag) {
	constexpr double CRUISING = 14.7, FULL_GAS = 12.2, HIGH_BOOST = 11.2;
	if (antilag)
		return HIGH_BOOST;
	const double rich = lerp(CRUISING, FULL_GAS, smoothstep(0.45, 0.9, gas));
	return lerp(rich, std::min(rich, HIGH_BOOST), smoothstep(0.5, 1.1, boost_bar));
}

// --- Turbo -------------------------------------------------------------------------------------

static constexpr double HEAT_OF_AIR = 1005;

void Turbocharger::fit(double its_full_air, double exhaust_c) {
	if (!has_turbo) {
		stop();
		return;
	}
	full_air = std::max(its_full_air, 0.1);
	full_kelvin = exhaust_c + KELVIN;
}

void Turbocharger::stop() {
	spin = pressure = boost_bar = vented = wasted = belt_load_nm = 0;
	was_on_gas = false;
}

void Turbocharger::step(double air, double exhaust_c, double gas, double upgrade, bool antilag, double delta) {
	vented = 0;
	if (!has_turbo)
		return;
	constexpr double SLOWEST = 0.04;
	vent_wait = std::max(0.0, vent_wait - delta);
	double flow = air / full_air, kelvin = exhaust_c + KELVIN;
	if (antilag) {
		flow = std::max(flow, 0.72);
		kelvin = std::max(kelvin, full_kelvin * 1.15);
	}
	const double target = upgrade * (1 - taper * smoothstep(1.0, 2.2, flow / upgrade));
	const double full_power = squeeze_power(full_air, max_boost_bar);
	// A turbine squeezes the gas harder the more flows through it, so its power rises steeply. In the game that
	// goes on for ever: more pressure makes more exhaust and that more pressure, and all of it comes at once. In a
	// real one the gas gets close to the speed of sound, so it can't rise as steeply and the pressure builds up.
	const double heat = kelvin / full_kelvin;
	double turbine = full_power * (like_game ? surplus : 1.35) * std::min(std::pow(flow, like_game ? 3 : 2) * heat * heat, 3.0);
	// The wastegate opens as the pressure gets close. A real one hangs on a spring that gives way little by little.
	turbine *= 1 - (like_game ? smoothstep(0.94, 1.06, spin * spin / target) : smoothstep(0.65, 1.33, spin * spin / target));
	// With the throttle closed the valve lets the air go round, and the wheel still churns it.
	const double moved = std::max(flow, stalls && !like_game && gas < 0.15 ? 0.6 : 0.22);
	const double compressor = full_power * moved * spin * spin, drag = full_power * bearing_drag * spin * spin;
	const double full_energy = 0.5 * shaft_inertia * std::pow(full_shaft_rpm * RPM_TO_RAD, 2);
	const double energy = spin * spin + (turbine - compressor - drag) * delta / full_energy;
	spin = std::clamp(std::sqrt(std::max(energy, 0.0)), SLOWEST, std::sqrt(upgrade) * 1.1);
	pressure = max_boost_bar * spin * spin;
	wasted = smoothstep(0.7, 1.0, spin * spin / upgrade) * std::min(air / full_air, 1.2);
	boost_bar = pressure * (0.25 + 0.75 * gas);
	if (gas > 0.55) {
		was_on_gas = true;
	} else if (gas < 0.15 && was_on_gas && pressure > 0.35 * max_boost_bar) {
		was_on_gas = false;
		if (vent_wait <= 0) {
			vent_wait = 0.25;
			vented = std::clamp(spin * spin / upgrade, 0.0, 1.0);
		}
	}
}

double Turbocharger::belt_bar(double rpm, double upgrade) const {
	const double fast = std::max(rpm / belt_full_rpm, 0.0);
	// Air leaks back between the lobes, and at low revs it has more time for that. A wheel throws it outwards,
	// which goes with the square of its speed.
	const double share = kind == Charger::Centrifugal ? fast * fast : 1 - std::exp((kind == Charger::Screw ? -10 : -7) * fast);
	return max_boost_bar * upgrade * share;
}

double Turbocharger::belt_nm(double rpm, double air, double bar) const {
	const double omega = std::max(rpm, 100.0) * RPM_TO_RAD, fast = rpm / belt_full_rpm;
	// Its bearings and gears always rub, about a fiftieth of what it takes at full pressure and revs.
	const double rubs = 0.02 * squeeze_power(full_air, max_boost_bar) * fast * fast;
	return (squeeze_power(air, bar) + rubs) / omega;
}

void Turbocharger::step_belt(double rpm, double air, double gas, double upgrade, double delta) {
	vented = wasted = 0;
	vent_wait = std::max(0.0, vent_wait - delta);
	spin = rpm / belt_full_rpm;
	pressure = belt_bar(rpm, upgrade);
	// Off the gas a flap lets the air go round, or a centrifugal one lets it out. A two stroke that has nothing
	// else to breathe with keeps all of it.
	boost_bar = always ? pressure : pressure * std::clamp(gas, 0.0, 1.0);
	belt_load_nm = belt_nm(rpm, air, boost_bar);
	if (gas > 0.55) {
		was_on_gas = true;
	} else if (gas < 0.15 && was_on_gas) {
		was_on_gas = false;
		if (kind == Charger::Centrifugal && vent_wait <= 0 && pressure > 0.35 * max_boost_bar) {
			vent_wait = 0.25;
			vented = std::clamp(pressure / (max_boost_bar * upgrade), 0.0, 1.0);
		}
	}
}

double Turbocharger::squeeze_power(double air, double bar) const {
	return air / 1000 * HEAT_OF_AIR * (outlet_c(bar) - AMBIENT_C);
}

double Turbocharger::outlet_c(double bar) const {
	return AMBIENT_C + (AMBIENT_C + KELVIN) * (std::pow(1 + std::max(bar, 0.0), 0.286) - 1) / compressor_efficiency;
}

void Intercooler::step(double air, double squeezed_c, double car_speed, double delta) {
	const double taken = (squeezed_c - core_c) * takes_out;
	intake_c = squeezed_c - taken;
	const double heat_in = air / 1000 * HEAT_OF_AIR * taken;
	const double heat_out = (core_c - AMBIENT_C) * (still_cooling + wind_cooling * std::fabs(car_speed));
	core_c = std::clamp(core_c + (heat_in - heat_out) * delta / heat_capacity, AMBIENT_C, 160.0);
}

double Intercooler::density() const {
	return std::clamp((full_power_c + KELVIN) / (intake_c + KELVIN), weakest, 1.0);
}

// --- Engine ------------------------------------------------------------------------------------

static constexpr double START_C = 68, OVERHEAT_C = 112;
static constexpr double LIMITER_CUT_S = 0.042, LIMITER_FREE_S = 0.052, STARTER_S = 0.65;

// The drivetrain for the revs that the engine really has. What depends on those moves along with them.
static DriveSpec for_own_revs(const EngineSpec &spec) {
	DriveSpec d = spec.drive;
	const double slow = spec.idle_rpm / d.idle_rpm, fast = spec.redline_rpm / d.max_rpm;
	d.idle_rpm = spec.idle_rpm;
	d.stall_rpm *= slow;
	d.max_rpm = spec.redline_rpm;
	if (spec.dyno.boost_full_rpm > 0)
		d.boost_full_rpm = spec.dyno.boost_full_rpm;
	d.converter_stall_rpm = std::max(d.converter_stall_rpm * fast, d.idle_rpm * 1.3);
	d.shift_up_rpm *= fast;
	d.shift_down_rpm *= fast;
	d.calm_up_rpm *= fast;
	d.calm_down_rpm *= fast;
	d.kick_down_rpm = d.kick_down_rpm > 0 ? d.kick_down_rpm * fast : 0.9 * d.shift_up_rpm;
	// Shorter gears for faster engines, so the car drives as fast in each.
	for (double &ratio : d.ratios)
		ratio *= fast;
	d.reverse_ratio *= fast;
	return d;
}

CarEngine::CarEngine(const EngineSpec &spec) :
		drive(for_own_revs(spec)), game_drive(spec.drive), own_drive(drive), own_idle(spec.idle_rpm), own_redline(spec.redline_rpm), breathing(spec) {
	turbo.has_turbo = spec.turbo.boost_bar > 0;
	turbo.max_boost_bar = spec.turbo.boost_bar;
	turbo.shaft_inertia = drive.shaft_inertia;
	turbo.full_shaft_rpm = drive.shaft_rpm;
	turbo.taper = drive.taper;
	turbo.stalls = spec.turbo.vent == Vent::None;
	turbo.chatters = turbo.stalls || (spec.turbo.vent == Vent::Usual && drive.turbo_chatters);
	turbo.quiet = spec.turbo.vent == Vent::Recirculating;
	turbo.shafts = spec.turbo.shafts;
	turbo.kind = spec.turbo.kind;
	turbo.always = spec.block.two_stroke && spec.block.crankcase == 0;
	if (turbo.belt()) // How much of the work only warms the air.
		turbo.compressor_efficiency = turbo.kind == Charger::Roots ? 0.6 : turbo.kind == Charger::Screw ? 0.72 : 0.75;
	fit_turbo();
	reset();
}

void CarEngine::set_curve(CfdCurve measured) {
	curve = std::move(measured);
	fit_turbo();
}

void CarEngine::set_mode(TorqueMode wanted) {
	if (wanted != mode) {
		mode = wanted;
		drive = mode == TorqueMode::Cfd ? own_drive : game_drive;
		if (!stalled)
			settle();
	}
	fit_turbo();
}

double CarEngine::sound_rpm() const {
	if (stalled)
		return rpm() * own_idle / drive.idle_rpm;
	return std::max(lerp(own_idle, own_redline, inverse_lerp(drive.idle_rpm, drive.max_rpm, rpm())), own_idle * 0.4);
}

double CarEngine::filling_at(double at_rpm, double boost_share) const {
	if (!uses_cfd())
		return breathing.filling(at_rpm);
	const CfdPoint p = curve.at(at_rpm);
	return lerp(p.filling, p.boosted_filling, std::clamp(boost_share, 0.0, 1.0));
}

// Works out what full pressure takes from the engine it sits on.
void CarEngine::fit_turbo() {
	turbo.like_game = mode == TorqueMode::Preset;
	turbo.belt_full_rpm = drive.max_rpm;
	const double kpa = air_and_fuel::ATMOSPHERE + turbo.max_boost_bar * 100;
	turbo.fit(air_and_fuel::air(breathing.litres, filling_at(drive.boost_full_rpm, 1), drive.boost_full_rpm, kpa, 60), exhaust_at(1, drive.boost_full_rpm));
}

void CarEngine::reset() {
	settle();
	coolant_c = START_C;
	oil_c = START_C - 4;
	exhaust_c = 340;
	intercooler.reset();
}

void CarEngine::warm_up() {
	reset();
	coolant_c = 88;
	oil_c = 90;
}

void CarEngine::settle() {
	omega_rad_s = drive.idle_rpm * RPM_TO_RAD;
	stalled = cranking = switched_off = false;
	turbo.stop();
	manifold_kpa = 34;
	spark_on = true;
	on_limiter = antilag_active = false;
	throttle_pos = limiter_timer = starter_timer = unburnt = 0;
	air = last_shaft_torque = 0;
}

void CarEngine::carry_on(const CarEngine &was) {
	omega_rad_s = was.omega_rad_s;
	stalled = was.stalled, cranking = was.cranking, switched_off = was.switched_off;
	throttle_pos = was.throttle_pos, manifold_kpa = was.manifold_kpa;
	coolant_c = was.coolant_c, oil_c = was.oil_c, exhaust_c = was.exhaust_c, intercooler = was.intercooler;
	turbo.spin = was.turbo.spin, turbo.pressure = was.turbo.pressure, turbo.boost_bar = was.turbo.boost_bar;
	vents = was.vents;
}

double CarEngine::temp_norm() const {
	return std::clamp((coolant_c - AMBIENT_C) / (OVERHEAT_C - AMBIENT_C), 0.0, 1.3);
}

double CarEngine::torque(double throttle, double at_rpm) const {
	const double bar = turbo.belt() ? turbo.belt_bar(at_rpm, std::max(boost, 1.0)) : turbo.pressure;
	const double boosted = turbo.has_turbo ? std::clamp(bar / full_boost(), 0.0, 1.0) : 1;
	const double belt = turbo.belt() && at_rpm < drive.max_rpm
			? turbo.belt_nm(at_rpm, air_and_fuel::air(breathing.litres, filling_at(at_rpm, boosted), at_rpm, air_and_fuel::ATMOSPHERE + 100 * bar, intercooler.intake_c), bar) * throttle
			: 0;
	const double power = boost * fuel_flow * condition * intercooler.density();
	if (uses_cfd()) {
		const CfdPoint p = curve.at(at_rpm);
		if (at_rpm >= drive.max_rpm)
			return p.closed_nm - p.friction_nm;
		return lerp(p.closed_nm, lerp(p.open_nm, p.boosted_nm, boosted) * power, throttle) - p.friction_nm - belt;
	}
	if (at_rpm >= drive.max_rpm)
		return -braking();
	const double base = drive.peak_torque_nm * power * breathing.share(at_rpm) * (turbo.has_turbo ? 1 - drive.boost_share * (1 - boosted) : 1);
	return base * throttle - braking() * inverse_lerp(drive.idle_rpm, drive.max_rpm, std::max(at_rpm, drive.idle_rpm)) * (1 - throttle) - belt;
}

double CarEngine::take_petrol() {
	const double taken = petrol;
	petrol = 0;
	return taken;
}

// How heavy two driven wheels are to spin up, in kg*m^2.
static constexpr double WHEELS_INERTIA = 4.4;

double CarEngine::step_automatic(double gas, double trans_omega, double gear_ratio, bool handbrake, double car_speed, double delta) {
	if (stalled) {
		// Switched off, it waits for the key and the starter.
		if (!ignition || switched_off) {
			step_core(gas, 0, car_speed, true, delta);
			return 0;
		}
		// Otherwise an automatic never stalls.
		stalled = false;
		omega_rad_s = std::max(omega_rad_s, drive.idle_rpm * RPM_TO_RAD);
	}
	const bool in_gear = gear_ratio != 0 && !handbrake;
	const double coupled = std::max(trans_omega, 0.0), stall_omega = drive.converter_stall_rpm * RPM_TO_RAD;
	double load = 0, wheel_shaft = 0;
	if (in_gear) {
		const double stiffest = 0.7 / (delta * (1 / drive.inertia + gear_ratio * gear_ratio / WHEELS_INERTIA));
		// Fluid torque converter: slips below stall speed, multiplies torque at launch, locks up higher up.
		const double ahead = omega_rad_s - coupled, speed_ratio = coupled / std::max(omega_rad_s, 1.0);
		const double slip = std::clamp(1 - speed_ratio, 0.0, 1.0);
		// Off the gas it lets go, so the car rolls out and stands still instead of creeping on.
		// But not before the throttle has closed too, or a strong engine jumps up for a moment.
		const double pushes = uses_cfd() && rpm() > 1.5 * drive.idle_rpm ? std::max(gas, throttle_pos) : gas;
		const double on_gas = smoothstep(0, 0.05, pushes), net = std::max(last_shaft_torque, 0.0);
		if (ahead >= 0) {
			const double stall_factor = std::clamp(omega_rad_s / stall_omega, 0.12, 1.35);
			load = strongest_nm() / (stall_omega * stall_omega) * omega_rad_s * omega_rad_s * slip * (0.45 + 0.85 * gas) * stall_factor * on_gas;
			load = std::min(load, net + ahead * stiffest);
		} else {
			// Coasting: the wheels pull the engine up, and it slows them.
			load = ahead * std::min(3.8, stiffest);
		}
		const double locked = smoothstep(0.82, 0.96, speed_ratio) * on_gas;
		load = lerp(load, net + ahead * std::min(4.5, stiffest), locked);
		wheel_shaft = load * lerp(1, 1.55, slip);
	}
	antilag_active = antilag_allowed && drive.antilag && turbo.has_turbo && handbrake && gas > 0.55 && rpm() > drive.idle_rpm * 1.4;
	step_core(gas, load, car_speed, false, delta);
	return wheel_shaft;
}

double CarEngine::step_manual(double gas, double clutch_load, double car_speed, bool allow_crank, double delta) {
	antilag_active = antilag_allowed && drive.antilag && turbo.has_turbo && std::fabs(clutch_load) <= 1 && gas > 0.7 && rpm() > drive.idle_rpm * 2.2;
	return step_core(gas, clutch_load, car_speed, allow_crank, delta);
}

double CarEngine::step_locked(double gas, double shaft_omega, double car_speed, double delta) {
	antilag_active = false;
	omega_rad_s = std::max(shaft_omega, 0.0);
	return step_core(gas, 0, car_speed, false, delta, true);
}

double CarEngine::step_core(double gas, double external_load, double car_speed, bool allow_crank, double delta, bool locked) {
	const double idle = drive.idle_rpm;
	opened = std::clamp(gas, 0.0, 1.0);
	pop_cooldown = std::max(0.0, pop_cooldown - delta);
	pop_flash = std::max(0.0, pop_flash - delta * 6);
	vent_flash = std::max(0.0, vent_flash - delta * 4);
	if (!ignition && !stalled)
		stalled = switched_off = true;

	// 1. Starter and stall check.
	if (stalled) {
		const double drag = 22 * std::clamp(omega_rad_s / 5, 0.0, 1.0);
		const bool can_run = condition > 0 && ignition;
		throttle_pos = 0;
		antilag_active = false;
		if (!locked && allow_crank && starter && can_run) {
			cranking = true;
			starter_timer += delta;
			// Rhythmic compression pulses while cranking.
			const double compression = std::sin(omega_rad_s * starter_timer * 6) * 14;
			omega_rad_s = move_toward(omega_rad_s, 240 * RPM_TO_RAD, delta * 95) + compression * delta;
			// With an empty tank it still catches between two coughs, so nobody is stranded.
			if (starter_timer >= STARTER_S && fuel_flow > 0) {
				stalled = cranking = switched_off = false;
				starter_timer = 0;
				omega_rad_s = idle * 1.25 * RPM_TO_RAD;
			}
		} else {
			cranking = false;
			starter_timer = 0;
			if (locked && can_run && rpm() >= drive.stall_rpm * 1.4)
				stalled = switched_off = false; // Bump-started by rolling wheels!
			else if (!locked)
				// The wheels still turn it through the clutch, which can bump-start it.
				omega_rad_s = std::max(0.0, omega_rad_s - (drag + external_load) / drive.inertia * delta);
		}
		air = 0;
		push_air(0, car_speed, delta);
		update_heat(0, 0, car_speed, delta);
		last_shaft_torque = locked ? -drag : 0;
		return last_shaft_torque;
	}
	cranking = false;
	starter_timer = 0;

	// 2. Throttle plate and idle air control.
	const double cur_rpm = rpm();
	const double target_idle = idle + lerp(180, 0, std::clamp((coolant_c - AMBIENT_C) / 55, 0.0, 1.0));
	const double idle_air = std::clamp((target_idle - cur_rpm) / (idle * 0.45), 0.0, 0.35);
	throttle_pos = lerp(throttle_pos, std::clamp(std::max(opened, idle_air), 0.0, 1.0), 1 - std::exp(-28 * delta));

	// 3. Rev limiter. Each time it gets there it is cut for a moment, so it bounces.
	limiter_timer = cur_rpm >= drive.max_rpm * 0.992 ? LIMITER_CUT_S + LIMITER_FREE_S : std::max(0.0, limiter_timer - delta);
	on_limiter = limiter_timer > 0;
	spark_on = limiter_timer <= LIMITER_FREE_S;
	const bool fuel_cut = !drive.hard_limiter && on_limiter && !spark_on;

	// 4. The air it breathes spins the turbo, whose air the wind cools.
	air = air_and_fuel::air(breathing.litres, filling_at(cur_rpm, turbo.boost_bar / full_boost()), cur_rpm, manifold_kpa, intercooler.intake_c);
	push_air(throttle_pos, car_speed, delta);

	// 5. Manifold pressure.
	constexpr double ATM = air_and_fuel::ATMOSPHERE;
	const double target_kpa = ATM * (0.28 + 0.72 * std::pow(throttle_pos, 0.65)) + turbo.boost_bar * 100 * std::pow(throttle_pos, 0.85);
	manifold_kpa = lerp(manifold_kpa, target_kpa, 1 - std::exp(-36 * delta));

	// 6. Misfires from crash damage, low fuel, or overheating.
	const double knock = std::clamp((coolant_c - OVERHEAT_C) / 18, 0.0, 0.45);
	misfire_rate = std::clamp(damage_misfire + (fuel_starving && fuel_flow <= 0.05 ? 0.45 : 0) + knock * 0.25, 0.0, 0.85);
	double misfire = 1;
	if (misfire_rate > 0.01 && random() < misfire_rate * 0.35) {
		misfire = 0.25;
		unburnt += 25 * throttle_pos;
	}

	// 7. Combustion torque.
	const double power = boost * intercooler.density() * (1 - knock * 0.28) * condition * fuel_flow * misfire;
	// Against the boost with upgrades, because the power already counts those.
	const double boosted = turbo.has_turbo ? std::clamp(turbo.boost_bar / full_boost(), 0.0, 1.35) : 0;
	const CfdPoint cfd = curve.at(cur_rpm);
	double indicated;
	if (uses_cfd())
		indicated = lerp(cfd.open_nm, cfd.boosted_nm, boosted) * power * throttle_pos;
	else
		indicated = drive.peak_torque_nm * breathing.share(cur_rpm) * power * throttle_pos * (turbo.has_turbo ? 1 - drive.boost_share + drive.boost_share * boosted : 1);
	if (!spark_on || fuel_cut) {
		indicated = 0;
		if (!fuel_cut && throttle_pos > 0.2)
			unburnt += 45 * throttle_pos;
	}

	// 8. Pumping, friction and what holds it at idle.
	const double cold_friction = lerp(18, 0, std::clamp((oil_c - AMBIENT_C) / 55, 0.0, 1.0)) * std::clamp(cur_rpm / idle, 0.2, 1.2);
	// Sucking air past a closed throttle is what slows an engine most.
	const double vacuum = std::clamp((ATM - manifold_kpa) / (ATM * 0.72), 0.0, 1.0);
	double pumping;
	if (uses_cfd())
		// At full gas the pumping is already in the measured torque.
		pumping = -cfd.closed_nm * vacuum + cfd.friction_nm + cold_friction * lerp(0.22, 1, vacuum);
	else
		pumping = (braking() * inverse_lerp(idle, drive.max_rpm, std::max(cur_rpm, idle)) + cold_friction) * lerp(0.22, 1, vacuum);
	const double idle_assist = 42 * std::clamp((target_idle - cur_rpm) / (idle * 0.35), 0.0, 1.0) * (1 - opened) * condition;
	const double net = indicated + idle_assist - pumping - turbo.belt_load_nm;

	// 9. Overrun and antilag pops.
	update_pops(cur_rpm, delta);

	// 10. Petrol and heat. The injectors close when it is pushed along.
	if (!fuel_cut && !(opened < 0.02 && cur_rpm > idle * 1.7))
		petrol += air / afr() * delta;
	update_heat(indicated, cur_rpm, car_speed, delta);

	// 11. The flywheel, unless the wheels hold it.
	if (!locked)
		omega_rad_s = std::max(0.0, omega_rad_s + (net - external_load) / drive.inertia * delta);
	last_shaft_torque = net;
	return net;
}

void CarEngine::push_air(double throttle, double car_speed, double delta) {
	if (turbo.belt())
		turbo.step_belt(stalled ? 0 : rpm(), air, throttle, std::max(boost, 1.0), delta);
	else
		turbo.step(air, exhaust_c, throttle, std::max(boost, 1.0), antilag_active, delta);
	if (turbo.vented > 0) {
		vent_flash = vented_share = turbo.vented;
		vents++;
		vent_chatters = turbo.chatters;
	}
	if (turbo.has_turbo)
		intercooler.step(air, turbo.outlet_c(turbo.belt() ? turbo.boost_bar : turbo.pressure), car_speed, delta);
}

double CarEngine::full_boost() const {
	return std::max(turbo.max_boost_bar * std::max(boost, 1.0), 0.1);
}

double CarEngine::braking() const {
	// The engine that engine_braking_nm is meant for has 2 litres and 8 to 1.
	return drive.engine_braking_nm * breathing.litres / 2 * lerp(1, breathing.compression / 8, 0.5);
}

double CarEngine::exhaust_at(double gas, double at_rpm) const {
	return 280 + 540 * gas * std::clamp(at_rpm / drive.max_rpm, 0.1, 1.0);
}

void CarEngine::update_pops(double cur_rpm, double delta) {
	const double target = antilag_active ? 880 : exhaust_at(throttle_pos, cur_rpm);
	exhaust_c = lerp(exhaust_c, target, 1 - std::exp(-1.8 * delta));
	unburnt = std::max(0.0, unburnt - delta * 55);
	if (throttle_pos < 0.15 && cur_rpm > drive.max_rpm * 0.48)
		unburnt += delta * 60 * drive.pop_chance;
	if (antilag_active)
		unburnt += delta * 140;
	if (pop_cooldown <= 0 && unburnt > 24 && exhaust_c > 520) {
		const double chance = drive.pop_chance * (antilag_active || on_limiter ? 1.5 : 0.75);
		if (random() < chance * 0.35) {
			unburnt *= 0.25;
			pop_cooldown = antilag_active ? 0.075 : lerp(0.08, 0.22, random());
			pop_flash = 1;
		}
	}
}

void CarEngine::update_heat(double indicated, double cur_rpm, double car_speed, double delta) {
	const double heat_in = (std::max(indicated, 0.0) * (cur_rpm / std::max(drive.max_rpm, 100.0)) * 0.0154 + 2.2 * std::min(cur_rpm / drive.idle_rpm, 1.0)) * (antilag_active ? 1.35 : 1);
	const double airflow = 0.35 + std::clamp(std::fabs(car_speed) / 28, 0.0, 1.8);
	const double fan = coolant_c > 95 ? 1.2 : 0;
	const double cooled = (coolant_c - AMBIENT_C) * 0.042 * (airflow + fan) * lerp(1, 0.35, radiator_damage) * drive.cooling;
	coolant_c = std::clamp(coolant_c + (heat_in - cooled) * delta, AMBIENT_C, 132.0);
	oil_c = lerp(oil_c, coolant_c + 8 * throttle_pos, 1 - std::exp(-0.35 * delta));
}

double CarEngine::random() {
	luck ^= luck << 13;
	luck ^= luck >> 7;
	luck ^= luck << 17;
	return double(luck >> 11) * (1.0 / 9007199254740992.0);
}

// --- Gearbox and clutch ------------------------------------------------------------------------

static double rpm_of(double wheel_spin, double ratio) {
	return std::fabs(wheel_spin) * ratio * RAD_TO_RPM;
}

void Gearbox::shift(double speed, double max_rpm, double wheel_spin, double gas, double brake, double delta) {
	constexpr double LIMITER_WAIT = 0.3;
	time_left = std::max(0.0, time_left - delta);
	if (!automatic || neutral || reverse || time_left > 0)
		return;
	const double road_spin = std::max(speed, 0.0) / drive.wheel_radius_m, turning = std::max(wheel_spin, 0.0);
	const bool on = rpm_of(turning, drive.ratios[gear]) > max_rpm * 0.95;
	on_limiter = on ? on_limiter + delta : std::max(0.0, on_limiter - delta);
	const int top = int(drive.ratios.size()) - 1;
	double up = drive.shift_up_rpm, down = drive.shift_down_rpm;
	if (drive.calm_up_rpm > 0) {
		// The more gas or brake, the more revs. Off the gas it stays in its gear, to slow down with the engine.
		const double hurry = std::clamp(std::max(gas * gas, brake > 0.03 ? 0.35 + 0.35 * brake : 0), 0.0, 1.0);
		if (gas > 0.03)
			up = lerp(drive.calm_up_rpm, up, hurry);
		down = lerp(drive.calm_down_rpm, down, hurry);
	}
	if (gas > 0.9)
		down = std::max(down, drive.kick_down_rpm);
	if (gear < top && (rpm_of(road_spin, drive.ratios[gear]) > up || on_limiter > LIMITER_WAIT))
		shift_to(gear + 1);
	else if (gear > 0 && rpm_of(road_spin, drive.ratios[gear - 1]) < down && rpm_of(turning, drive.ratios[gear - 1]) < drive.shift_up_rpm)
		shift_to(gear - 1);
}

double Gearbox::ratio() const {
	if (neutral)
		return 0;
	if (reverse)
		return -drive.reverse_ratio;
	return time_left > 0 ? 0 : drive.ratios[gear];
}

double Gearbox::engine_rpm(double wheel_spin, double idle_rpm) const {
	// Wheels that turn against the gear leave the engine idling.
	const double with_gear = std::max(reverse ? -wheel_spin : wheel_spin, 0.0);
	return std::max(idle_rpm, rpm_of(with_gear, reverse ? drive.reverse_ratio : drive.ratios[gear]));
}

void Gearbox::put_in(int new_place) {
	neutral = new_place == 0;
	reverse = new_place < 0;
	gear = std::clamp(new_place - 1, 0, int(drive.ratios.size()) - 1);
}

void Gearbox::shift_to(int new_gear) {
	gear = new_gear;
	time_left = drive.shift_time_s;
	on_limiter = 0;
}

void Clutch::take_over(CarEngine &engine, const Gearbox &gearbox, double wheel_spin) {
	if (engine.stalled)
		return;
	if (!gearbox.neutral)
		engine.omega_rad_s = std::max(engine.omega_rad_s, gearbox.engine_rpm(wheel_spin, engine.drive.idle_rpm) * RPM_TO_RAD);
	bite = 1;
}

double Clutch::turn(CarEngine &engine, const Gearbox &gearbox, double wheel_spin, double gas, double pedal, double kick, double car_speed, double delta) {
	bite = std::min(1 - pedal, bite + delta / lerp(bite_time, kick_time, kick));
	const double ratio = gearbox.ratio();
	if (ratio != last_ratio) {
		last_ratio = ratio;
		holds = false;
	}
	double limit = ratio != 0 ? strongest * std::pow(std::max(bite, 0.0), 1.5) : 0;
	limit *= lerp(1, kick_push, kick) * slip_share(engine, gearbox);
	double passed = 0;
	if (limit <= 1) {
		holds = false;
		engine.step_manual(gas, 0, car_speed, true, delta);
	} else {
		passed = join(engine, gearbox, gas, limit, std::max(wheel_spin * ratio, 0.0), ratio, car_speed, delta);
	}
	if (engine.condition <= 0 || (engine.rpm() < engine.drive.stall_rpm && !slips_by_itself(engine, gearbox) && !engine.stalled))
		engine.stalled = true;
	return passed * ratio;
}

double Clutch::slip_share(const CarEngine &engine, const Gearbox &gearbox) const {
	// Lets go as the engine gets close to stalling. A higher gear still can stall it.
	if (!slips_by_itself(engine, gearbox))
		return 1;
	// An engine that idles faster than slip_rpm needs a higher one, or this would turn around.
	const double idle = engine.drive.idle_rpm * 0.8;
	return std::clamp(inverse_lerp(idle, std::max(slip_rpm, idle * 1.1), engine.rpm()), 0.0, 1.0);
}

bool Clutch::slips_by_itself(const CarEngine &engine, const Gearbox &gearbox) const {
	return !engine.stalled && (forgiving || gearbox.place() <= helped_gear);
}

// It holds once so little is needed to make the two turn equally fast, in newton metres. More than the
// drag of an engine that is off, or rolling wheels could never start it.
static constexpr double CLOSE = 30;

double Clutch::join(CarEngine &engine, const Gearbox &gearbox, double gas, double limit, double wheels, double ratio, double car_speed, double delta) {
	// Wheels that stop at once shouldn't take the engine with them.
	if (slips_by_itself(engine, gearbox) && wheels * RAD_TO_RPM < engine.drive.idle_rpm * 0.8)
		holds = false;
	if (holds && std::fabs(engine.last_shaft_torque) <= limit)
		return engine.step_locked(gas, wheels, car_speed, delta);
	// Slipping, it pushes with what the engine gives and with what brings the two together within one
	// step. All of the limit at once would throw light, spinning wheels far past the engine and back
	// again at the next step, and the car would never get faster than walking.
	const double together = 1 / (delta * (1 / engine.drive.inertia + ratio * ratio / WHEELS_INERTIA));
	const double ahead = engine.omega_rad_s - wheels;
	const double passed = std::clamp(engine.last_shaft_torque + ahead * together, -limit, limit);
	engine.step_manual(gas, passed, car_speed, false, delta);
	holds = std::fabs(passed) < limit && std::fabs(engine.omega_rad_s - wheels) * together < CLOSE;
	return passed;
}

void Powertrain::set_mode(TorqueMode wanted) {
	engine.set_mode(wanted);
	gearbox.drive = engine.drive;
}

Powertrain::Powertrain(const EngineSpec &spec) : engine(spec), gearbox(engine.drive), clutch(spec.drive.clutch_nm) {
	gearbox.automatic = false;
	gearbox.put_in(0);
}

void Powertrain::carry_on(const Powertrain &old) {
	engine.carry_on(old.engine);
	gearbox = old.gearbox;
	gearbox.drive = engine.drive;
	// The new box may have fewer gears.
	gearbox.gear = std::min(gearbox.gear, int(gearbox.drive.ratios.size()) - 1);
	const double strongest = clutch.strongest;
	clutch = old.clutch;
	clutch.strongest = strongest;
}

void Powertrain::step(const DriverInput &in, double delta) {
	const double wheel_spin = in.car_speed / gearbox.drive.wheel_radius_m;
	if (in.automatic) {
		// The driver only says which way. It picks the gear.
		const int way = std::clamp(in.gear, -1, 1);
		if (!gearbox.automatic || std::clamp(gearbox.place(), -1, 1) != way)
			gearbox.put_in(way);
	} else {
		if (gearbox.place() != in.gear)
			gearbox.put_in(in.gear);
		if (gearbox.automatic)
			clutch.take_over(engine, gearbox, wheel_spin);
	}
	gearbox.automatic = in.automatic;
	gearbox.shift(in.car_speed, engine.drive.max_rpm, wheel_spin, in.throttle, in.brake, delta);

	double load = in.load_nm;
	if (in.hold_nm > 0) {
		// What the engine gives, and what brings it down to idle within one step, but no more than that.
		const double spare = engine.last_shaft_torque + (engine.omega_rad_s - engine.drive.idle_rpm * RPM_TO_RAD) * engine.drive.inertia / delta - load;
		load += std::clamp(spare, 0.0, in.hold_nm);
	}
	if (gearbox.neutral && load != 0) {
		// A dyno instead of a gearbox. Its load can stall the engine, its brake can't.
		engine.step_manual(in.throttle, load, in.car_speed, true, delta);
		if (engine.rpm() < engine.drive.stall_rpm)
			engine.stalled = true;
		wheel_nm = 0;
	} else if (in.automatic) {
		const double ratio = gearbox.ratio();
		// Between two gears the gas closes, or the free engine would race to its limiter.
		const double opened = ratio != 0 || gearbox.neutral ? in.throttle : 0;
		wheel_nm = engine.step_automatic(opened, wheel_spin * ratio, ratio, in.handbrake, in.car_speed, delta) * ratio;
	} else {
		// The handbrake lets go of the engine, so sliding doesn't stall it.
		wheel_nm = clutch.turn(engine, gearbox, wheel_spin, in.throttle, in.handbrake ? 1 : in.clutch, in.kick, in.car_speed, delta);
	}
	// The handbrake also lets go of the wheels.
	if (in.handbrake)
		wheel_nm = 0;
}

// --- Dyno --------------------------------------------------------------------------------------

static constexpr double FAN_MPS = 40; // The big fan in front of the car.

double DynoBench::grid() const {
	const double range = engine.drive.max_rpm - engine.drive.idle_rpm;
	return range > 9000 ? 500 : range > 2500 ? 250 : 100;
}

double DynoBench::first_rpm() const {
	return std::ceil(engine.drive.idle_rpm * 1.3 / grid()) * grid();
}

DynoPoint DynoBench::point(const CarEngine &now, double rpm, double nm) const {
	DynoPoint p;
	p.rpm = rpm;
	p.torque_nm = nm;
	p.power_kw = nm * rpm * RPM_TO_RAD / 1000;
	p.power_hp = p.power_kw / 0.745699872;
	p.boost_bar = now.turbo.boost_bar;
	p.manifold_kpa = now.manifold_kpa;
	p.air_gps = now.air;
	p.afr = now.afr();
	const double all = air_and_fuel::air(now.litres(), 1, rpm, now.manifold_kpa, now.intercooler.intake_c);
	p.filling = all > 0 ? now.air / all : 0;
	return p;
}

std::vector<DynoPoint> DynoBench::constant_rpm(double throttle) const {
	std::vector<DynoPoint> points;
	CarEngine now = engine;
	now.warm_up();
	for (double rpm = first_rpm(); rpm < engine.drive.max_rpm * 0.99; rpm += grid()) {
		constexpr int HOLD = int(4 / STEP_S), MEASURE = int(0.5 / STEP_S);
		double sum = 0;
		for (int i = 0; i < HOLD; i++) {
			// The water of the test bench keeps it as warm at each speed. A big one would get too hot in this time.
			now.coolant_c = 88;
			now.oil_c = 90;
			const double nm = now.step_locked(throttle, rpm * RPM_TO_RAD, FAN_MPS, STEP_S);
			if (i >= HOLD - MEASURE)
				sum += nm;
		}
		points.push_back(point(now, rpm, sum / MEASURE));
	}
	return points;
}

double DynoBench::roller_for(double seconds) const {
	const double range = (engine.drive.max_rpm - engine.drive.idle_rpm) * RPM_TO_RAD;
	// It has its full torque only for a part of the pull.
	return std::max(0.7 * engine.strongest_nm() * seconds / range, engine.drive.inertia * 2);
}

std::vector<DynoPoint> DynoBench::inertia(double throttle, double seconds) const {
	std::vector<DynoPoint> points;
	CarEngine now = engine;
	now.warm_up();
	const double roller = std::max(roller_for(seconds) - engine.drive.inertia, 0.0), all = roller + engine.drive.inertia;
	double next = first_rpm();
	now.omega_rad_s = next * RPM_TO_RAD * 0.9;
	double last_rpm = now.rpm(), last_nm = 0;
	for (int i = 0; i < int(seconds * 6 / STEP_S) && next < engine.drive.max_rpm * 0.99; i++) {
		// The roller takes its share of the push. Both together turn as fast as the engine.
		const double load = now.last_shaft_torque * roller / all;
		now.step_manual(throttle, load, FAN_MPS, false, STEP_S);
		const double rpm = now.rpm(), nm = now.last_shaft_torque;
		while (next <= rpm && next < engine.drive.max_rpm * 0.99) {
			const double share = rpm > last_rpm ? std::clamp((next - last_rpm) / (rpm - last_rpm), 0.0, 1.0) : 1;
			points.push_back(point(now, next, lerp(last_nm, nm, share)));
			next += grid();
		}
		last_rpm = rpm;
		last_nm = nm;
	}
	return points;
}

} // namespace ngen
