#include "engine_plan.hpp"

#include <algorithm>
#include <cmath>

#include <nlohmann/json.hpp>

namespace ngen {

const std::vector<int> &counts_of(const EnginePlan &plan) {
	static const std::vector<int> in_line{ 1, 2, 3, 4, 5, 6, 8 }, two_banks{ 2, 4, 6, 8, 10, 12, 16 }, narrow{ 4, 5, 6 }, w{ 8, 12, 16 }, star{ 3, 5, 7, 9, 14 }, rotors{ 1, 2, 3, 4 }, up_to_8{ 2, 4, 6, 8 };
	switch (plan.shape) {
		case Rows::Inline: return in_line;
		case Rows::Narrow: return narrow;
		case Rows::W: return w;
		case Rows::Star: return star;
		case Rows::Rotary: return rotors;
		// Each cylinder of a two stroke has pipes enough for three others.
		default: return plan.strokes == 2 && plan.fuel == Fuel::Petrol ? up_to_8 : two_banks;
	}
}

bool can_two_stroke(Rows shape) {
	return shape != Rows::W && shape != Rows::Star && shape != Rows::Rotary;
}

bool boosted(Feed feed) {
	return feed != Feed::Airbox && feed != Feed::Trumpets;
}

std::vector<Feed> feeds_of(const EnginePlan &p) {
	// With nothing under its pistons to breathe with, it needs air from the first turn.
	if (p.strokes == 2 && p.fuel == Fuel::Diesel)
		return { Feed::Roots, Feed::Screw };
	std::vector<Feed> all{ Feed::Airbox, Feed::Trumpets, Feed::Turbo, Feed::Roots, Feed::Screw, Feed::Centrifugal };
	if (p.shape == Rows::Rotary)
		all.erase(all.begin() + 1);
	return all;
}

bool has_chambers(const EnginePlan &p) {
	return p.strokes == 2 && p.fuel == Fuel::Petrol && p.chambers && p.breathing != Feed::Turbo;
}

bool two_sided(Rows shape) {
	return shape != Rows::Inline && shape != Rows::Narrow && shape != Rows::Star && shape != Rows::Rotary;
}

bool can_split_turbo(const EnginePlan &p) {
	return (p.shape == Rows::Rotary ? p.rotors : p.cylinders) > 1;
}

static bool splits(const EnginePlan &p) {
	return p.breathing == Feed::Turbo && (p.turbo == Turbos::Twin || p.turbo == Turbos::TwinScroll);
}

// How much gas all of its turbos let through, beside one that fits.
static double turbo_flow(const EnginePlan &p) {
	return p.turbo == Turbos::Small ? 0.7 : p.turbo == Turbos::Big ? 1.5 : 1;
}

Range revs_of(const EnginePlan &p) {
	if (p.shape == Rows::Rotary)
		return { 5000, 11000 };
	const bool diesel = p.fuel == Fuel::Diesel;
	const double metres_per_second = diesel ? 15 : 26; // Of the piston on average. Formula 1 gets to 26.
	return { diesel ? 1800.0 : 3000.0, std::min(diesel ? 5500.0 : 20000.0, metres_per_second * 30000 / p.stroke_mm) };
}

Range compression_of(const EnginePlan &p) {
	if (p.strokes == 2) // Of the whole stroke, though it only starts to squeeze when the ports are closed.
		return p.fuel == Fuel::Diesel ? Range{ 15, 22 } : Range{ 7, 16 };
	return p.shape == Rows::Rotary ? Range{ 7, 11 } : p.fuel == Fuel::Diesel ? Range{ 14, 22 } : Range{ 6, 14 };
}

// In which order one row of cylinders fires.
static std::vector<int> row_order(int count) {
	switch (count) {
		case 3: return { 0, 2, 1 };
		case 4: return { 0, 2, 3, 1 };
		case 5: return { 0, 1, 3, 4, 2 };
		case 6: return { 0, 4, 2, 5, 1, 3 };
		case 8: return { 0, 5, 1, 4, 7, 2, 6, 3 };
	}
	std::vector<int> order;
	for (int i = 0; i < count; i++)
		order.push_back(i);
	return order;
}

// Even cylinders are on the left and odd ones on the right.
static void fire(BlockSpec &b, const EnginePlan &p) {
	const double angle = p.shape == Rows::V45 ? 45 : p.shape == Rows::V60 ? 60 : p.shape == Rows::V72 || (p.shape == Rows::W && p.cylinders == 12) ? 72 : p.shape == Rows::Flat ? 180 : 90;
	b.fires.clear();
	b.gaps.clear();
	b.vee = two_sided(p.shape) ? angle : 0;
	b.stagger = p.shape == Rows::Narrow || p.shape == Rows::W ? 5.3 : 0;
	b.star = p.shape == Rows::Star;
	if (b.star) {
		// Numbered as they fire, which is every second one around the crank.
		for (int i = 0; i < p.cylinders; i++)
			b.fires.push_back(i);
		return;
	}
	if (!two_sided(p.shape)) {
		b.fires = row_order(p.cylinders);
		return;
	}
	if (p.shape == Rows::V90 && p.cylinders == 8 && p.cross_plane && p.strokes == 4) {
		// Left, right, right, left, right, left, left, right: each side fires unevenly, and that burbles.
		b.fires = { 0, 7, 3, 2, 5, 4, 6, 1 };
		return;
	}
	for (int c : row_order(p.cylinders / 2)) {
		b.fires.push_back(2 * c);
		b.fires.push_back(2 * c + 1);
	}
	// In a V two rods share a pin, so the second bang comes when the crank has turned from one side to the
	// other. A V6 has split pins that make it even, and a flat engine a pin for each rod.
	if (p.shape == Rows::Flat || p.shape == Rows::W || p.cylinders == 6)
		return;
	const double both = (p.strokes == 2 ? 720.0 : 1440.0) / p.cylinders;
	const double first = p.cylinders == 2 && p.strokes == 4 ? 360 - angle : std::fmod(angle, both);
	if (first < 1) // Both at once would be half as many, so this one needs a pin for each rod.
		return;
	for (int i = 0; i < p.cylinders; i++)
		b.gaps.push_back(i % 2 ? both - first : first);
}

void put_right(EnginePlan &p) {
	auto keep = [](double &number, double low, double high) { number = std::isfinite(number) ? std::clamp(number, low, high) : low; };
	auto nearest = [](const std::vector<int> &counts, int wanted) {
		return *std::min_element(counts.begin(), counts.end(), [&](int a, int b) { return std::abs(a - wanted) < std::abs(b - wanted); });
	};
	p.strokes = p.strokes == 2 && can_two_stroke(p.shape) ? 2 : 4;
	if (p.shape == Rows::Rotary) {
		p.fuel = Fuel::Petrol;
		p.rotors = nearest(counts_of(p), std::clamp(p.rotors, 0, 100));
	} else {
		p.cylinders = nearest(counts_of(p), std::clamp(p.cylinders, 0, 100));
	}
	const std::vector<Feed> feeds = feeds_of(p);
	if (std::find(feeds.begin(), feeds.end(), p.breathing) == feeds.end())
		p.breathing = feeds[0];
	if (splits(p) && !can_split_turbo(p))
		p.turbo = Turbos::Fits;
	if (p.valve == Vent::Usual)
		p.valve = Vent::Open;
	keep(p.bore_mm, 40, 140);
	keep(p.stroke_mm, 35, 150);
	keep(p.rotor_width_mm, 50, 100);
	keep(p.compression, compression_of(p).low, compression_of(p).high);
	keep(p.redline_rpm, revs_of(p).low, revs_of(p).high);
	keep(p.boost_bar, 0.2, 2);
	keep(p.intake_cm, 5, 80);
	keep(p.header_cm, 10, 120);
	keep(p.header_width, 0.5, 2);
	keep(p.tail_width, 0.4, 2);
	keep(p.uneven, 0, 1);
	keep(p.tail_m, 0.3, 4);
	keep(p.tuned, 0.5, 1.1);
}

// From the ports of a rotary to its silencer, or to the turbo and there. Returns where the tail starts.
static std::string rotary_exhaust(EngineSpec &e, const EnginePlan &p, double wide) {
	auto part = [&](ExhaustPart::Kind kind) -> ExhaustPart & {
		e.exhaust.emplace_back();
		e.exhaust.back().kind = kind;
		return e.exhaust.back();
	};
	auto volume = [&](const std::string &id, double room, double kelvin) {
		ExhaustPart &v = part(ExhaustPart::Volume);
		v.id = id, v.litres = room, v.kelvin = kelvin;
	};
	const bool turbo = p.breathing == Feed::Turbo;
	const int joins = splits(p) ? 2 : 1;
	for (int i = 0; i < joins; i++)
		volume(i ? "join2" : "join", 0.1 * p.rotors / joins, turbo ? HOT : WARM);
	for (int r = 0; r < p.rotors; r++) {
		const std::string port = "port" + std::to_string(r);
		volume(port, 0.04, HOT);
		for (int side = 0; side < 3; side++) {
			ExhaustPart &way = part(ExhaustPart::Primary); // Through the housing.
			way.cylinder = 3 * r + side, way.to = port, way.metres = 0.08, way.cm2 = 11 * wide;
		}
		ExhaustPart &pipe = part(ExhaustPart::Pipe);
		const double off = p.rotors > 1 ? 2.0 * r / (p.rotors - 1) - 1 : 0;
		pipe.from = port, pipe.to = joins > 1 && r % 2 ? "join2" : "join", pipe.metres = p.header_cm / 100 * (1 + 0.4 * p.uneven * off), pipe.cm2 = 13 * wide * p.header_width;
	}
	if (!turbo)
		return "join";
	volume("down", 0.6, WARM);
	for (int i = 0; i < joins; i++) {
		ExhaustPart &wheel = part(ExhaustPart::Gap);
		wheel.from = i ? "join2" : "join", wheel.to = "down", wheel.cm2 = 4.8 * p.rotors * wide * p.redline_rpm / 7000 * turbo_flow(p) / joins;
	}
	return "down";
}

// An expansion chamber for each cylinder.
static void add_chambers(EngineSpec &e, const EnginePlan &p) {
	const int count = e.cylinders();
	for (int c = 0; c < count; c++) {
		e.exhaust.emplace_back();
		ExhaustPart &one = e.exhaust.back();
		one.kind = ExhaustPart::Chamber, one.cylinder = c, one.kelvin = 650;
		// Bends and frames never leave room for all of them to be as long.
		const double off = count > 1 ? 2.0 * c / (count - 1) - 1 : 0, open = e.valves.exhaust_closes - e.valves.exhaust_opens;
		// A wave has to get to its end and back while the port is open, about 510 metres in a second.
		one.metres = 42.5 * open / (p.tuned * p.redline_rpm) * (1 + 0.12 * p.uneven * off);
		one.cm2 = 1.1 * e.valves.exhaust_cm2 * p.header_width;
		one.belly = 6 / p.header_width;
		one.end_cm2 = 0.45 * e.valves.exhaust_cm2 * p.tail_width;
		one.after_m = 0.1 * p.tail_m, one.box_m = 0.15 * p.tail_m, one.wool = 60;
	}
}

EngineSpec build(EnginePlan &p) {
	put_right(p);
	EngineSpec e;
	const bool turbo = p.breathing == Feed::Turbo, blown = boosted(p.breathing), two_stroke = p.strokes == 2, trumpets = p.breathing == Feed::Trumpets, rotary = p.shape == Rows::Rotary, diesel = p.fuel == Fuel::Diesel;
	const double red = p.redline_rpm, fast = (red - 7000) / 1000;
	e.name = "own";
	e.block.bore = p.bore_mm / 1000, e.block.stroke = p.stroke_mm / 1000;
	e.block.compression = p.compression;
	e.block.rod_ratio = red > 11000 ? 2.0 : 1.6;
	e.block.strength = { 1.03, 0.95, 1.04, 0.98, 1.02, 0.94, 1.05, 0.99, 1.0, 0.97, 1.02, 0.96 };
	e.block.diesel = diesel;
	e.block.two_stroke = two_stroke, e.block.crankcase = two_stroke && !diesel ? 1.4 : 0;
	const int count = rotary ? 3 * p.rotors : p.cylinders;
	if (rotary) {
		e.block.set_rotors(p.rotors, 0.105, 0.015, p.rotor_width_mm / 1000);
		// The rotors take turns, and so do the sides of each.
		e.block.fires.clear();
		for (int side = 0; side < 3; side++)
			for (int r = 0; r < p.rotors; r++)
				e.block.fires.push_back(3 * r + side);
	} else {
		fire(e.block, p);
	}
	if (p.shape == Rows::Star) {
		// Rods long enough to keep the cylinders apart where they meet.
		const int around = count % 2 ? count : count / 2;
		e.block.rod_ratio = std::clamp(0.45 + (0.3 + 0.55 / std::tan(3.14159265 / around)) * p.bore_mm / p.stroke_mm, 1.7, 4.0);
	}
	const double litres = e.litres(), breath = litres * red / 7000 * (blown ? 1 + 0.45 * p.boost_bar : 1);
	e.redline_rpm = red;
	e.idle_rpm = std::round((red < 7000 ? 700 + 200 * red / 7000 : 900 * std::pow(red / 7000, 1.4)) * (count < 3 ? 1.15 : 1) / 10) * 10;
	if (diesel)
		e.idle_rpm = std::round((350 + 0.1 * red) / 10) * 10;
	if (two_stroke && !diesel)
		e.idle_rpm = std::round((900 + 0.07 * red) / 10) * 10;
	if (rotary) // The more the ports are open together, the less it likes to run slowly.
		e.idle_rpm = p.ports == Ports::Side ? 800 : p.ports == Ports::Bridge ? 1100 : 1500;

	// Longer cams for more revs, and valves as big as fit in the head.
	const double longer = std::clamp(fast, -3.0, 12.0), piston = 3.14159265 / 4 * p.bore_mm * p.bore_mm / 100;
	const double size = std::clamp(0.145 + 0.006 * fast, 0.115, 0.225);
	e.valves = { 342 - 2.0 * longer, 588 + 2.7 * longer, 126 - 1.8 * longer, 381 + 1.8 * longer, size * piston, 0.78 * size * piston };
	const double wide = p.rotor_width_mm / 80;
	if (rotary) {
		// Degrees of the shaft before or after its top and bottom, of which each is 1/1.5 here. The side ports are
		// those of the RX-7, the peripheral ones about those of Mazda's racing engines, and a bridge is in between.
		struct Timing {
			double in_before_top, in_after_bottom, out_before_bottom, out_after_top, in_cm2;
		};
		const Timing t = p.ports == Ports::Side ? Timing{ -32, 50, 75, 48, 10 } : p.ports == Ports::Bridge ? Timing{ 50, 62, 75, 52, 11.5 } : Timing{ 86, 75, 73, 65, 13 };
		e.valves = { 360 - t.in_before_top / 1.5, 540 + t.in_after_bottom / 1.5, 180 - t.out_before_bottom / 1.5, 360 + t.out_after_top / 1.5, t.in_cm2 * wide, 9 * wide };
	}

	if (two_stroke && diesel) {
		// The piston uncovers a ring of ports at the bottom, and all of the valves let the exhaust out at the top.
		e.valves = { 132, 228, 88, 236, 0.42 * piston, 0.24 * piston };
	} else if (two_stroke) {
		// How long the ports stay open says how high it revs, and how little it does below that.
		const double out = std::clamp(152 + 3.6 * (red - 4000) / 1000, 148.0, 200.0), in = 115 + 0.4 * (out - 160);
		const double big = std::clamp(0.26 + 0.014 * (red - 4000) / 1000, 0.24, 0.42);
		e.valves = { 180 - in / 2, 180 + in / 2, 180 - out / 2, 180 + out / 2, 1.15 * big * piston, big * piston };
	}

	const double runner = p.intake_cm / 100, throttle = 14 * breath;
	if (trumpets) {
		const double each = e.valves.intake_cm2 * 1.15;
		e.intake = { IntakeKind::Trumpets, each, 1.1, std::max(runner - 0.1, 0.04), each, 0.05 * litres / count * 6 / 2.4, 0.05 * litres / count * 6 / 2.4, 0.12, each * 1.15, 0.45 / std::sqrt(count) };
	} else {
		e.intake = { blown ? IntakeKind::Turbo : IntakeKind::Airbox, throttle, 0.55, runner, e.valves.intake_cm2 * 1.3, litres * 1.3, 2.5 * litres, 0.4, throttle * 1.3, 0.9 };
	}
	if (rotary)
		e.intake.runner_cm2 = 1.3 * e.valves.intake_cm2;
	if (two_stroke && !diesel) {
		// It takes all of its air at every turn, through a carburettor about as wide as a third of the piston.
		e.intake.runner_cm2 = 1.1 * e.valves.intake_cm2, e.intake.runner_m = e.intake.mouth_m = std::max(0.4 * runner, 0.04);
		if (trumpets)
			e.intake.throttle_cm2 = 1.2 * e.valves.intake_cm2, e.intake.mouth_cm2 = 2 * e.valves.intake_cm2, e.intake.plenum_litres = 0.02 * e.valves.intake_cm2, e.intake.box_litres = 0.03 * e.valves.intake_cm2;
		else
			e.intake.throttle_cm2 *= 1.5, e.intake.mouth_cm2 *= 2;
	}
	if (two_stroke && diesel) // Only its fuel obeys the pedal. The air comes as it likes.
		e.intake.closed_cm2_per_litre = 0.5 * throttle / litres, e.intake.runner_m = 0.06;
	// When the pressure is there: early with a small wheel, late with a big one. Two small ones have less to speed up than
	// one that fits, and a twin scroll gets a harder push from each bang.
	const double lag = !turbo ? 1 : p.turbo == Turbos::Small ? 0.76 : p.turbo == Turbos::Big ? 1.28 : p.turbo == Turbos::Twin ? 0.92 : p.turbo == Turbos::TwinScroll ? 0.86 : 1;
	const int shafts = turbo && p.turbo == Turbos::Twin ? 2 : 1;
	const double across = turbo ? std::sqrt(turbo_flow(p) / shafts) : 1; // Of each wheel, beside one that fits.
	if (turbo)
		e.turbo = { p.boost_bar, 0.31 * red * lag, 0.51 * red * lag, Charger::Turbo, shafts, across, p.valve };
	else if (blown) // Of a belt it is there from the start, except that of a centrifugal one.
		e.turbo = { p.boost_bar, p.breathing == Feed::Centrifugal ? 0.3 * red : 0.02 * red, p.breathing == Feed::Centrifugal ? red : 0.35 * red,
			p.breathing == Feed::Roots ? Charger::Roots : p.breathing == Feed::Screw ? Charger::Screw : Charger::Centrifugal };

	// --- The exhaust
	const bool two = two_sided(p.shape), chambers = has_chambers(p);
	const int ends = two && p.two_exhausts ? 2 : 1;
	const double header = 1.55 * e.valves.exhaust_cm2 * p.header_width, tail = 13 * breath * p.tail_width / (ends == 2 ? 1.7 : 1);
	auto part = [&](ExhaustPart::Kind kind) -> ExhaustPart & {
		e.exhaust.emplace_back();
		e.exhaust.back().kind = kind;
		return e.exhaust.back();
	};
	auto volume = [&](const std::string &id, double room, double kelvin) {
		ExhaustPart &v = part(ExhaustPart::Volume);
		v.id = id, v.litres = room, v.kelvin = kelvin;
	};
	const int banks = two ? 2 : 1, groups = splits(p) ? 2 : banks;
	for (int bank = 0; bank < groups && !rotary && !chambers; bank++)
		volume(bank ? "right" : "left", std::max(0.1, header * 0.012) * (turbo ? 2.5 : 1), HOT);
	for (int c = 0; c < count && !rotary && !chambers; c++) {
		ExhaustPart &pipe = part(ExhaustPart::Primary);
		const int row = count / banks, place = c / banks;
		const double off = row > 1 ? 2.0 * place / (row - 1) - 1 : 0, side = two ? (c % 2 ? 0.5 : -0.5) : 0;
		pipe.cylinder = c, pipe.cm2 = header, pipe.to = two && c % 2 ? "right" : "left";
		if (!two && groups == 2) {
			// Two turbos take half of the row each. The two ways into a twin scroll take turns.
			const auto turn = std::find(e.block.fires.begin(), e.block.fires.end(), c) - e.block.fires.begin();
			pipe.to = (p.turbo == Turbos::Twin ? c >= (count + 1) / 2 : turn % 2 == 1) ? "right" : "left";
		}
		pipe.metres = p.header_cm / 100 * (1 + 0.7 * p.uneven * (0.6 * off + 0.8 * side));
	}
	std::vector<std::string> from{ "left", "right" };
	if (chambers) {
		add_chambers(e, p);
	} else if (rotary) {
		from = { rotary_exhaust(e, p, wide) };
	} else if (turbo) {
		// One wheel for each exhaust. It is what the gas has to squeeze through.
		for (int i = 0; i < ends; i++)
			volume(i ? "down2" : "down", 0.6, WARM);
		for (int bank = 0; bank < groups; bank++) {
			ExhaustPart &wheel = part(ExhaustPart::Gap);
			wheel.from = from[size_t(bank)], wheel.to = bank && ends == 2 ? "down2" : "down", wheel.cm2 = 4 * litres * red / 7000 * turbo_flow(p) / groups;
		}
		from = { "down", "down2" };
	} else if (two && ends == 1) {
		volume("join", std::max(0.2, tail * 0.012), WARM);
		for (int bank = 0; bank < 2; bank++) {
			ExhaustPart &pipe = part(ExhaustPart::Pipe);
			pipe.from = from[size_t(bank)], pipe.to = "join", pipe.metres = 0.5 + 0.12 * p.uneven * bank, pipe.cm2 = tail * 0.6;
		}
		from = { "join" };
	}
	for (int i = 0; i < ends && !chambers; i++) {
		ExhaustPart &pipe = part(ExhaustPart::Tail);
		pipe.from = from[size_t(i)], pipe.cm2 = tail;
		const double metres = p.tail_m * (1 + 0.05 * i);
		pipe.metres = metres * 0.5, pipe.box_m = metres * 0.2, pipe.after_m = metres * 0.3, pipe.wool = 40;
	}

	e.voice.rough = red > 11000 ? 0.03 : 0.045, e.voice.rough_off = 0.16;
	e.voice.rattle = std::clamp(1.8 - 0.1 * red / 1000, 0.4, 1.5);
	e.voice.rasp = turbo ? 0.2 : 0.07;
	e.voice.pops = 0.4;
	if (diesel)
		e.voice.rattle = 2.6, e.voice.pops = 0, e.voice.rough_off = 0.12;
	if (two_stroke && !diesel) {
		// What is left of the last bang spoils the next at a closed throttle, so it misses many. Nothing in it
		// clicks, but its piston rattles in a dry cylinder.
		e.voice.rough = 0.05, e.voice.rough_off = 0.3, e.voice.missed_off = 0.28, e.voice.valve_noise = 0;
		e.voice.rattle = 1.3, e.voice.rasp = 0.2, e.voice.pops = 0.1, e.voice.hiss_tail = 0.08;
	}
	if (rotary) {
		// It has no valves to click and little that rattles, but it burns unevenly at low revs.
		e.voice.rough = 0.06, e.voice.rough_off = 0.2, e.voice.missed_off = 0.12, e.voice.rattle = 0.5;
		e.voice.valve_noise = 0, e.voice.hiss_tail = 0.1;
	}
	// About what the engines with a known dyno need.
	const double racing = std::clamp((red - 9000) / 9000, 0.0, 1.0);
	e.dyno = blown ? DynoSpec{ 2.3, 0.85, 0.25, 5, 13, 0, 0.5 } : DynoSpec{ 3.5, 1.06 + 0.98 * racing, 0.5, 5, 13, 0, 0.53 + 0.37 * racing };
	if (turbo) // The gas gets out more easily through a big one, and its air stays cooler. An estimate.
		e.dyno.heat *= p.turbo == Turbos::Big ? 1.06 : p.turbo == Turbos::Small ? 0.98 : 1;
	if (diesel) // Heat and valves like the truck, but small ones breathe better.
		e.dyno = { 1.8, 1.07, 0, -30, 13, 0, 0.42 };
	if (two_stroke) // Nothing of its timing needs help, and chambers don't either.
		e.dyno = { chambers ? 1.6 : 3.0, diesel ? 1.35 : 1.3, 1, 0, 16, 0 };
	if (rotary) { // With a turbo like the RX-7, and without about as strong as tuned ones of their kind are.
		e.dyno = { blown ? 1.83 : p.ports == Ports::Side ? 2.6 : 3.4, 1.04, 0.384, 0.663, 12, 0 };
		if (!blown && p.ports != Ports::Side)
			e.dyno.heat = p.ports == Ports::Bridge ? 1.25 : 1.5, e.dyno.intake_later = p.ports == Ports::Bridge ? 12 : 25;
	}

	DriveSpec &d = e.drive;
	const double nm = 95 * litres * (two_stroke ? 0.75 : 1) * (blown ? 1 + 0.8 * p.boost_bar : 1), short_gears = red / 7600;
	d.idle_rpm = e.idle_rpm, d.max_rpm = red;
	d.peak_torque_nm = nm, d.engine_braking_nm = 34 * litres;
	d.cam_peak_rpm = red * 0.62, d.cam_overlap = std::clamp(40 + 6 * fast, 20.0, 90.0);
	d.inertia = std::max(0.02, (0.045 + 0.07 * litres * (two_stroke ? 0.5 : 1)) * std::pow(7000 / red, 1.2));
	d.stall_rpm = 0.45 * e.idle_rpm, d.converter_stall_rpm = std::max(0.37 * red, 1.4 * e.idle_rpm);
	d.boost_full_rpm = 0.51 * red * lag;
	if (!blown)
		d.boost_share = 0;
	const double wheel = std::sqrt(breath / 2.6);
	d.shaft_inertia = 4.4e-5 * std::pow(wheel, 3), d.shaft_rpm = 125000 / wheel;
	// Something twice as wide is thirty two times as hard to spin up, but needs half the speed.
	d.shaft_inertia *= shafts * std::pow(across, 5), d.shaft_rpm /= across;
	if (turbo && p.turbo == Turbos::Small)
		d.taper = 0.22; // It can't push that much air at high revs.
	if (blown && !turbo) { // What fits its size: big ones turn slower.
		const double size = std::clamp(std::cbrt(breath / 5), 0.6, 1.8);
		d.shaft_rpm = (p.breathing == Feed::Roots ? 14000 : p.breathing == Feed::Screw ? 17000 : 52000) / size;
	}
	d.turbo_chatters = turbo && p.valve == Vent::None, d.antilag = turbo && !diesel;
	d.lies_along = two;
	d.pop_chance = e.voice.pops;
	d.clutch_nm = std::max(300.0, 1.7 * nm);
	for (double &ratio : d.ratios)
		ratio *= short_gears;
	d.reverse_ratio *= short_gears;
	d.shift_up_rpm = 0.91 * red, d.shift_down_rpm = 0.70 * red;

	static const char *const NAMES[] = { "straight ", "V", "V", "V", "flat ", "V", "VR", "W", "radial ", "" };
	static const char *const FEEDS[] = { " turbo", "", "", " with a Roots blower", " with a screw blower", " with a centrifugal blower" };
	static const char *const TURBOS[] = { " turbo", " small turbo", " big turbo", " twin turbo", " twin scroll turbo" };
	const char *feed = turbo ? TURBOS[int(p.turbo)] : FEEDS[int(p.breathing)];
	char about[200];
	if (rotary)
		snprintf(about, sizeof about, "%.1f rotary%s: %d rotor%s of %.0f mm, up to %.0f", e.sold_litres(), feed, p.rotors, p.rotors > 1 ? "s" : "", p.rotor_width_mm, red);
	else
		snprintf(about, sizeof about, "%.*f %s%d%s%s%s, %.0f by %.0f mm, up to %.0f", e.sold_litres() < 0.95 ? 2 : 1, e.sold_litres(), NAMES[int(p.shape)], count, two_stroke ? " two stroke" : "", diesel ? " diesel" : "", feed, p.bore_mm, p.stroke_mm, red);
	e.about = about;
	return e;
}

using json = nlohmann::json;
NLOHMANN_JSON_SERIALIZE_ENUM(Rows, { { Rows::Inline, "inline" }, { Rows::V60, "v60" }, { Rows::V72, "v72" }, { Rows::V90, "v90" }, { Rows::Flat, "flat" }, { Rows::V45, "v45" }, { Rows::Narrow, "vr" }, { Rows::W, "w" }, { Rows::Star, "radial" }, { Rows::Rotary, "rotary" } })
NLOHMANN_JSON_SERIALIZE_ENUM(Fuel, { { Fuel::Petrol, "petrol" }, { Fuel::Diesel, "diesel" } })
NLOHMANN_JSON_SERIALIZE_ENUM(Ports, { { Ports::Side, "side" }, { Ports::Bridge, "bridge" }, { Ports::Peripheral, "peripheral" } })
NLOHMANN_JSON_SERIALIZE_ENUM(Feed, { { Feed::Turbo, "turbo" }, { Feed::Airbox, "airbox" }, { Feed::Trumpets, "trumpets" }, { Feed::Roots, "roots" }, { Feed::Screw, "screw" }, { Feed::Centrifugal, "centrifugal" } })
NLOHMANN_JSON_SERIALIZE_ENUM(Turbos, { { Turbos::Fits, "fits" }, { Turbos::Small, "small" }, { Turbos::Big, "big" }, { Turbos::Twin, "twin" }, { Turbos::TwinScroll, "twin_scroll" } })
NLOHMANN_JSON_SERIALIZE_ENUM(Vent, { { Vent::Open, "open" }, { Vent::Recirculating, "recirculating" }, { Vent::None, "none" } })
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(EnginePlan, title, shape, cylinders, bore_mm, stroke_mm, compression, redline_rpm, breathing, boost_bar, turbo, valve, cross_plane, intake_cm, header_cm, header_width, tail_width, uneven, two_exhausts, tail_m, fuel, strokes, chambers, tuned, rotors, rotor_width_mm, ports)

std::string to_json(const EnginePlan &plan) {
	json j;
	to_json(j, plan);
	return j.dump(1);
}

bool from_json(const std::string &text, EnginePlan &to, std::string &why) {
	try {
		const json j = json::parse(text);
		if (!j.is_object())
			throw std::runtime_error("a plan is an object in braces");
		EnginePlan plan;
		from_json(j, plan);
		if (!j.contains("valve") && plan.boost_bar > 0.95) // Before one could choose, those with this much boost fluttered.
			plan.valve = Vent::None;
		to = std::move(plan);
		return true;
	} catch (const std::exception &e) {
		why = e.what();
		return false;
	}
}

} // namespace ngen
