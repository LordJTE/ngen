// What an engine is built like, and how that turns into a recipe for the live engine.
//
// Lengths in metres, areas in square centimetres, volumes in litres, angles in degrees of the crank,
// temperatures in kelvin and pressures in bar above the air outside, like in Gunkride's engines.py.
#pragma once
#include <string>
#include <vector>

namespace ngen {

inline constexpr double HOT = 950, WARM = 700, COOL = 500;

struct BlockSpec {
	// Cylinders in the order they fire, numbered from 0, and the degrees between the bangs.
	std::vector<int> fires{ 0, 2, 3, 1 };
	std::vector<double> gaps; // Empty is even.
	// Differences between the cylinders. No real engine is perfectly even.
	std::vector<double> strength{ 1.03, 0.94, 1.05, 0.97, 1.02, 0.93, 1.06, 0.99 };
	double bore = 0.085, stroke = 0.085;
	double rod_ratio = 1.6; // Length of the conrod as a share of the stroke.
	double compression = 9.0;
	bool diesel = false;
	// Degrees between two rows of cylinders, which take turns from the left. Only for looks: 0 is one row,
	// and below that the name of the engine says it.
	double vee = -1;
	double stagger = 0; // Degrees that the cylinders of one row lean to its left and right in turn, as in a VR6. Looks.
	bool star = false;  // Around the crank, each where it has to be to fire in turn. Only for looks, too.
	// Above 0 it is a rotary with so many rotors, and every side of a rotor counts as a cylinder: 0 to 2 are
	// the first rotor's. Bore and stroke are then of a piston as big as that side, see set_rotors().
	int rotors = 0;
	// It fires every time a piston gets to the top. The gaps are then 360 degrees together, and the valves
	// count from 0 to 360: where the piston uncovers its ports, or a blown one opens its exhaust valves.
	bool two_stroke = false;
	double crankcase = 1.4; // How much a two stroke squeezes the air under its pistons. 0 needs a blower instead.
	double rotor_radius = 0, eccentricity = 0, rotor_width = 0;
	void set_rotors(int count, double radius, double off_centre, double width);
};

struct ValveSpec {
	// 0 is the firing top dead centre, 360 the overlap. A rotary has ports instead, and its shaft turns one
	// and a half degrees for each of these.
	double intake_opens = 342, intake_closes = 588, exhaust_opens = 128, exhaust_closes = 380;
	double intake_cm2 = 8.0, exhaust_cm2 = 6.5;
};

enum class IntakeKind { Turbo, Airbox, Trumpets };

struct IntakeSpec {
	IntakeKind kind = IntakeKind::Turbo;
	double throttle_cm2 = 28.0;
	// What still gets in with the pedal up, for each litre of the engine.
	double closed_cm2_per_litre = 0.55;
	double runner_m = 0.32, runner_cm2 = 10.8;
	double plenum_litres = 2.4;  // For trumpets it is the port of one cylinder.
	// Airbox: the box and its snorkel. Trumpets: the space above one throttle, and the trumpet.
	double box_litres = 6.0, mouth_m = 0.45, mouth_cm2 = 38.0;
	double gain = 0.9;           // How much of the open mouths reaches the ear.
};

// What pushes the air in: a turbine in the exhaust, or a belt from the crank. Roots blowers and screws push as
// much with each turn, and a centrifugal one much more the faster it goes.
enum class Charger { Turbo, Roots, Screw, Centrifugal };

// Where the squeezed air goes when the throttle closes: with a loud sigh into the open, quietly back into the intake,
// or with no valve at all back through the wheel, which flutters. Usual is as drive.turbo_chatters says.
enum class Vent { Usual, Open, Recirculating, None };

struct TurboSpec {
	double boost_bar = 0;        // 0 has no turbo.
	double from_rpm = 2200, full_rpm = 3600;
	Charger kind = Charger::Turbo;
	int shafts = 1;              // Two small ones whistle beside each other.
	double size = 1;             // Of each, beside what fits the engine. Only for looks: its lag is in the numbers of the drivetrain.
	Vent vent = Vent::Usual;
};

// One piece of the exhaust. They are named, so pieces can be put together in any way.
struct ExhaustPart {
	enum Kind {
		Volume,  // A joint or chamber: id, litres, kelvin, walls.
		Primary, // From a cylinder's exhaust valves to a volume: cylinder, to, metres, cm2.
		Pipe,    // Between two volumes: from, to, metres, cm2, kelvin, rub, soak.
		Gap,     // A tight squeeze between two volumes, such as a turbine: from, to, cm2.
		Tail,    // Pipe, silencer and tail pipe: from, cm2, metres, box_m, after_m, wool, chamber...
		Open,    // A pipe with an open end: from, metres, cm2, kelvin, gain.
		// The whole exhaust of one cylinder of a two stroke: cylinder, metres up to the end of its chamber, cm2 at the
		// port, belly, end_cm2 of the thin pipe after it, after_m of that, and box_m and wool of its silencer.
		Chamber,
	};
	Kind kind = Volume;
	std::string id, from, to;
	int cylinder = 0;
	double metres = 0, cm2 = 0, litres = 0, kelvin = HOT;
	double walls = 30, rub = 0.012, soak = 0, gain = 1;
	// Only for a tail. Wool soaks up the pulses, the chamber is empty litres after it, and there may
	// be a second silencer: a pipe and another chamber.
	double belly = 6, end_cm2 = 0; // Only for a chamber: how many times as wide as the port it gets.
	double box_m = 0, after_m = 0, wool = 63, chamber_litres = 0, second_m = 0, second_litres = 0;
};

struct VoiceSpec {
	// How uneven the bangs are at full gas and off it, and how often one is missed off the gas.
	double rough = 0.05, rough_off = 0.14, missed_off = 0.05;
	double hiss_valves = 0.2, hiss_tail = 0.05;
	// How loud the metal, the silencer's walls and the valves are next to the exhaust.
	double metal = 0.30, walls = 0.22, valve_noise = 0.07;
	double rattle = 1.0;         // How much this block rattles.
	double rasp = 0.25;
	// Only in the realistic voices. Bite is how much further than usual loud waves pile up into a front at speed, which
	// is rough and bright without any hiss. Rush is how loud the hiss behind the pipe is.
	double bite = 0, rush = 1;
	double pops = 0;             // How often it bangs in the exhaust off the gas.
	// Evens out the loudness. A top of 0 still has to be worked out, see calibrate().
	double top = 0, trim = 1;
	// The same for the realistic voice: its loudness at full gas. 0 still has to be worked out.
	double real_top = 0;
};

// How the dyno's copy of the engine differs from the one that makes the sound. The live engine is tuned
// for the ear: it breathes too little for a real engine, and gets too much work out of the air it has.
// So the CFD sweep runs a corrected copy. The sound never uses any of this.
struct DynoSpec {
	double flow = 2.5;          // How much wider all openings and pipes are.
	double heat = 0.75;         // Share of the heat that the bangs give.
	double overlap = 0.3;       // Share of the degrees that both valves are open together.
	double intake_later = 10;   // Degrees that the intake closes later.
	double octane = 12;         // The highest squeeze() that its petrol stands before it knocks.
	double boost_full_rpm = 0;  // Where the real turbo gives full pressure. 0 is as in Gunkride, see DriveSpec.
	double choke_mach = 0.6;    // How fast the intake valves let air through before they choke, see breath_share().
};

// What the drivetrain needs to know: Gunkride's EnginePresets and the parts around the engine.
struct DriveSpec {
	// Gunkride's own limits. With the CFD curve it uses those of the engine itself, see EngineSpec.
	double idle_rpm = 950, max_rpm = 7600;
	double peak_torque_nm = 380; // Only for the Gunkride curve. CFD measures its own.
	double engine_braking_nm = 70;
	double valve_flow = 0.42, cam_peak_rpm = 4300, cam_overlap = 34;
	double inertia = 0.19, stall_rpm = 420, converter_stall_rpm = 2650;
	double boost_full_rpm = 3600; // Where the exhaust alone just about holds full pressure.
	double boost_share = 0.35, shaft_inertia = 4.4e-5, shaft_rpm = 125000, taper = 0;
	bool turbo_chatters = false, antilag = false, hard_limiter = true, lies_along = false;
	double pop_chance = 0.4, cooling = 1.0;
	double clutch_nm = 620;
	std::vector<double> ratios{ 17.0, 12.0, 9.0, 7.2, 6.0 }; // With the final drive in it.
	double reverse_ratio = 16.0, wheel_radius_m = 0.33;
	bool straight_gears = false; // Teeth without a slant, as in a race car. They are stronger, and whine.
	double shift_up_rpm = 6900, shift_down_rpm = 5400, shift_time_s = 0.14;
	// Where an automatic shifts with hardly any gas, and in between with more. 0 shifts at the same revs always,
	// as in Gunkride.
	double calm_up_rpm = 0, calm_down_rpm = 0;
	// With the pedal on the floor it takes a lower gear up to here. 0 is as in Gunkride, and the engine's own
	// drivetrain fills it in.
	double kick_down_rpm = 0;
};

struct EngineSpec {
	std::string name, about;
	BlockSpec block;
	ValveSpec valves;
	IntakeSpec intake;
	TurboSpec turbo;
	std::vector<ExhaustPart> exhaust;
	double idle_rpm = 900, redline_rpm = 7000; // Of the engine itself, and of its sound.
	VoiceSpec voice;
	DynoSpec dyno;
	DriveSpec drive;
	// When this isn't empty it is used as it is, and the pipes above are only for show.
	std::string raw_recipe;

	int cylinders() const { return int(block.fires.size()); }
	double litres() const;       // What it pumps in two turns of the shaft, like any four stroke.
	double sold_litres() const;  // What it says on the car: a rotary counts only one side of each rotor, and a two stroke one turn.
	// Turns of the crank in the gas sums for one of the real shaft.
	double turns() const { return block.rotors > 0 ? 2.0 / 3 : 1; }
	// Degrees of the crank from one bang of a cylinder to its next.
	double cycle() const { return block.two_stroke ? 360 : 720; }
};

// The names of all built in engines, and one of them. False when there is none with that name.
const std::vector<std::string> &preset_names();
bool find_preset(const std::string &name, EngineSpec &to);
// Its name for people, and about how heavy its car is. For others the name itself, and a usual car.
const char *preset_title(const std::string &name);
double car_mass_kg(const std::string &name);

// False when it can't be built, and then why says what is wrong with it.
bool validate(const EngineSpec &spec, std::string &why);

// The text that live::Engine::load() reads. The spec has to be valid.
std::string make_recipe(const EngineSpec &spec);

// The same for the dyno: corrected as spec.dyno says, and without luck, which would shake the curve.
std::string make_dyno_recipe(const EngineSpec &spec);

// And for the realistic voice: it breathes like the dyno's copy, but keeps its luck and its pops.
std::string make_real_recipe(const EngineSpec &spec);

// Reads what the drivetrain has to know out of a recipe that somebody else wrote.
bool spec_from_recipe(const std::string &recipe, EngineSpec &to, std::string &why);

// Runs the live engine to find voice.top and voice.trim. Takes about a second on all cores. Quick is a
// tenth of the work and about as good, for phones.
bool calibrate(EngineSpec &spec, bool quick = false);

std::string to_json(const EngineSpec &spec);
bool from_json(const std::string &text, EngineSpec &to, std::string &why);

} // namespace ngen
