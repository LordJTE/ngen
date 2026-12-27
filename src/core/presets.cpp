// The engines of Gunkride: engines.py for the sound, engine_presets.gd for the drivetrain.
//
// The torque, revs and gears that Gunkride's cars change come from its cars/*.tres, and the loudness and
// pops from its sounds/engines/*.tres. What the real engines gave comes from their makers' data, for the
// dyno only. The few numbers that nobody has are marked with "estimate".
#include "cfd_dyno.hpp"
#include "topology.hpp"

#include <map>
#include <algorithm>
#include <cmath>
#include <functional>
#include <utility>

namespace ngen {

namespace {

using Runner = std::pair<double, std::string>; // How long, and to which volume.

struct Builder {
	EngineSpec e;

	Builder(const char *name, const char *about) {
		e.name = name;
		e.about = about;
	}
	void block(double bore, double stroke, double compression, std::vector<int> fires = { 0, 2, 3, 1 }) {
		e.block.bore = bore;
		e.block.stroke = stroke;
		e.block.compression = compression;
		e.block.fires = std::move(fires);
	}
	void revs(double idle, double redline) {
		e.idle_rpm = idle;
		e.redline_rpm = redline;
	}
	void turbo(double bar, double from = 2200, double full = 3600) { e.turbo = { bar, from, full }; }

	// The intakes, after the valves and the block are known.
	void turbo_intake(double closed = 0.55) {
		e.intake = { IntakeKind::Turbo, 28.0, closed, 0.32, e.valves.intake_cm2 * 1.35, e.litres() * 1.2, 6.0, 0.45, 38.0, 0.9 };
	}
	void open_intake(double loud, double runner, double box, double snorkel, double mouth) {
		e.intake = { IntakeKind::Airbox, 30.0, 0.55, runner, e.valves.intake_cm2 * 1.3, e.litres() * 1.3, box, snorkel, mouth, 0.9 * loud };
	}
	void trumpets(double closed, double port, double runner, double runner_cm2, double length, double mouth, double gain) {
		e.intake = { IntakeKind::Trumpets, runner_cm2, closed, runner, runner_cm2, port, port, length, mouth, gain };
	}

	// The pieces of the exhaust, in the order of engines.py.
	ExhaustPart &part(ExhaustPart::Kind kind) {
		e.exhaust.emplace_back();
		e.exhaust.back().kind = kind;
		return e.exhaust.back();
	}
	void vol(const std::string &id, double litres, double kelvin = HOT) {
		ExhaustPart &p = part(ExhaustPart::Volume);
		p.id = id, p.litres = litres, p.kelvin = kelvin;
	}
	void primary(int cylinder, double metres, double cm2, const std::string &to) {
		ExhaustPart &p = part(ExhaustPart::Primary);
		p.cylinder = cylinder, p.metres = metres, p.cm2 = cm2, p.to = to;
	}
	void primaries(double cm2, const std::vector<Runner> &runners) {
		for (size_t c = 0; c < runners.size(); c++)
			primary(int(c), runners[c].first, cm2, runners[c].second);
	}
	void pipe(double metres, double cm2, const std::string &from, const std::string &to) {
		ExhaustPart &p = part(ExhaustPart::Pipe);
		p.metres = metres, p.cm2 = cm2, p.from = from, p.to = to;
	}
	void gap(const std::string &from, const std::string &to, double cm2) {
		ExhaustPart &p = part(ExhaustPart::Gap);
		p.from = from, p.to = to, p.cm2 = cm2;
	}
	void open(double metres, double cm2, const std::string &from, double gain) {
		ExhaustPart &p = part(ExhaustPart::Open);
		p.metres = metres, p.cm2 = cm2, p.from = from, p.gain = gain, p.kelvin = WARM;
	}
	ExhaustPart &tail(const std::string &from, double cm2, double before, double box, double after, double wool, double chamber = 0) {
		ExhaustPart &p = part(ExhaustPart::Tail);
		p.from = from, p.cm2 = cm2, p.metres = before, p.box_m = box, p.after_m = after, p.wool = wool, p.chamber_litres = chamber;
		return p;
	}
	void into_turbo(const std::vector<double> &runners, double cm2, double manifold, double wheel) {
		vol("manifold", manifold);
		for (size_t c = 0; c < runners.size(); c++)
			primary(int(c), runners[c], cm2, "manifold");
		vol("down", 0.6, WARM);
		gap("manifold", "down", wheel);
	}

	void drive(double idle, double cam_peak, double overlap, double inertia, double stall, double converter, double pops, double cooling) {
		DriveSpec &d = e.drive;
		d.idle_rpm = idle;
		d.cam_peak_rpm = cam_peak;
		d.cam_overlap = overlap;
		d.inertia = inertia;
		d.stall_rpm = stall;
		d.converter_stall_rpm = converter;
		d.pop_chance = pops;
		d.cooling = cooling;
	}
	void shaft(double full, double share, double inertia, double rpm, double taper, bool chatters, bool antilag) {
		DriveSpec &d = e.drive;
		d.boost_full_rpm = full;
		d.boost_share = share;
		d.shaft_inertia = inertia;
		d.shaft_rpm = rpm;
		d.taper = taper;
		d.turbo_chatters = chatters;
		d.antilag = antilag;
	}

	// Gunkride's cars/*.tres. The usual ones are those of the first car.
	void car(double torque, std::vector<double> ratios = { 17.0, 12.0, 9.0, 7.2, 6.0 }, double most = 7600, double up = 6900, double down = 5400) {
		DriveSpec &d = e.drive;
		d.peak_torque_nm = torque;
		d.ratios = std::move(ratios);
		d.max_rpm = most;
		d.shift_up_rpm = up;
		d.shift_down_rpm = down;
	}

	// What makes the dyno's copy give the torque and power that the maker of the real engine gives, as
	// `ngen_cli --fit` finds it. The numbers it was fitted to are next to each.
	void real(double flow, double heat, double overlap, double intake_later, double choke_mach, double boost_full_rpm = 0) {
		e.dyno = { flow, heat, overlap, intake_later, 12, boost_full_rpm, choke_mach };
		// Its maker chose petrol and timing that go with it.
		e.dyno.octane = std::max(12.0, 1.02 * squeeze(e, e.turbo.boost_bar));
	}

	// Loudness and pops as in sounds/engines/*.tres, and the loudness that calibrate_real() finds.
	EngineSpec done(double top, double trim, double pops, double real_top) {
		e.voice.top = top;
		e.voice.trim = trim;
		e.voice.pops = pops;
		e.voice.real_top = real_top;
		if (e.turbo.boost_bar <= 0)
			e.drive.boost_share = 0;
		return e;
	}
};

EngineSpec dealta() {
	Builder b("lancia_delta_integrale", "2.0 turbo four with a long stroke, balance shafts and a cast manifold");
	b.block(0.084, 0.090, 8.0);
	b.turbo(1.0);
	b.revs(950, 7000);
	b.e.valves = { 344, 586, 126, 378, 8.6, 6.4 };
	b.turbo_intake();
	b.into_turbo({ 0.34, 0.24, 0.22, 0.31 }, 11.5, 0.7, 8.0);
	b.tail("down", 28.0, 1.5, 0.45, 1.1, 49);
	b.drive(950, 4300, 34, 0.19, 420, 2650, 0.55, 1.0);
	b.shaft(3600, 0.36, 4.4e-5, 125000, 0.0, false, true);
	b.car(380);
	b.real(1.72, 0.884, 0, 4.19, 0.5, 2700); // 298 Nm at 3000, 197 hp at 5500
	return b.done(0.257746, 0.947, 0.6, 0.7094);
}

EngineSpec bolbo() {
	Builder b("volvo_240_turbo", "2.1 turbo red block, two valves, heavy and lazy, with two big silencers");
	b.block(0.092, 0.080, 7.5);
	b.turbo(0.7, 2000, 3300);
	b.revs(850, 6200);
	b.e.valves = { 350, 578, 134, 374, 7.4, 5.4 };
	b.e.voice.rough = 0.045, b.e.voice.rough_off = 0.16, b.e.voice.rattle = 1.5;
	b.e.voice.hiss_tail = 0.01;
	b.turbo_intake();
	b.into_turbo({ 0.26, 0.17, 0.17, 0.26 }, 10.5, 0.9, 7.5);
	ExhaustPart &tail = b.tail("down", 26.0, 1.3, 0.35, 0.7, 31, 5.0);
	tail.second_m = 1.2, tail.second_litres = 3.0;
	b.drive(850, 3300, 24, 0.27, 380, 2250, 0.25, 1.1);
	b.shaft(3300, 0.28, 9.0e-5, 118000, 0.12, false, false);
	b.e.drive.hard_limiter = false, b.e.drive.lies_along = true;
	b.car(470, { 14.5, 10.0, 7.4, 5.9, 5.1 }, 6200, 5600, 4300);
	b.real(2.88, 0.778, 0.364, 5, 0.62); // 240 Nm at 3750, 153 hp at 5500
	return b.done(0.0131291, 0.894, 0.15, 0.1056);
}

EngineSpec primavera() {
	Builder b("nissan_primera", "2.0 without a turbo, 4-2-1 pipes, touring car style. All breath and rasp");
	b.block(0.086, 0.086, 10.5);
	b.revs(950, 7900);
	b.e.valves = { 332, 602, 120, 392, 10.5, 8.2 };
	b.e.voice.rasp = 0.07;
	b.open_intake(1.3, 0.30, 5.0, 0.35, 42);
	b.vol("outer", 0.12);
	b.vol("inner", 0.12);
	b.primaries(11.5, { { 0.42, "outer" }, { 0.40, "inner" }, { 0.41, "inner" }, { 0.43, "outer" } });
	b.vol("join", 0.2, WARM);
	b.pipe(0.42, 15.5, "outer", "join");
	b.pipe(0.45, 15.5, "inner", "join");
	b.tail("join", 25.0, 1.5, 0.40, 0.9, 42);
	b.drive(950, 6800, 60, 0.15, 450, 2800, 0.25, 1.05);
	b.car(375, { 17.0, 12.0, 8.9, 7.0, 5.7 });
	b.real(3.6, 1.09, 0.438, -4.41, 0.44); // 181 Nm at 4800, 148 hp at 6400
	return b.done(0.661431, 0.807, 0.3, 2.018);
}

EngineSpec floral() {
	Builder b("nissan_laurel_c33", "2.0 turbo, a smooth straight six with a big open pipe");
	b.block(0.078, 0.0697, 8.5, { 0, 4, 2, 5, 1, 3 });
	b.turbo(0.9);
	b.revs(900, 7800);
	b.e.valves = { 340, 592, 124, 382, 7.6, 6.0 };
	b.e.voice.rough = 0.035;
	b.turbo_intake();
	b.vol("front", 0.3);
	b.vol("back", 0.3);
	b.vol("down", 0.6, WARM);
	b.primaries(9.5, { { 0.36, "front" }, { 0.27, "front" }, { 0.20, "front" }, { 0.19, "back" }, { 0.26, "back" }, { 0.35, "back" } });
	b.gap("front", "down", 4.6);
	b.gap("back", "down", 4.6);
	b.gap("front", "back", 3.0);
	b.tail("down", 40.0, 1.9, 0.45, 1.1, 36);
	b.drive(900, 5000, 42, 0.21, 420, 2700, 0.5, 1.0);
	b.shaft(3800, 0.34, 3.6e-5, 130000, 0.08, true, false);
	b.e.drive.lies_along = true;
	b.car(450, { 17.0, 12.0, 8.9, 7.0, 5.6 });
	b.real(3.4, 0.778, 0.54, 5, 0.36, 2850); // 265 Nm at 3200, 202 hp at 6400
	return b.done(0.491211, 1.03, 0.5, 1.022);
}

EngineSpec wrz() {
	Builder b("subaru_impreza_wrx", "2.0 turbo flat four. One side's pipe is much longer, which makes the rumble");
	b.block(0.092, 0.075, 8.0, { 0, 2, 1, 3 });
	b.turbo(1.0);
	b.revs(850, 7600);
	b.e.valves = { 342, 590, 122, 384, 9.6, 7.4 };
	b.e.block.strength = { 1.03, 0.94, 1.0, 0.98 };
	b.turbo_intake();
	b.vol("right", 0.15);
	b.vol("left", 0.15);
	b.vol("up", 0.25);
	b.vol("down", 0.6, WARM);
	b.primaries(13.0, { { 0.16, "right" }, { 0.30, "left" }, { 0.34, "right" }, { 0.14, "left" } });
	b.pipe(0.95, 14.0, "left", "right");
	b.pipe(0.42, 15.5, "right", "up");
	b.gap("up", "down", 8.5);
	b.tail("down", 38.0, 1.6, 0.40, 1.0, 27);
	b.drive(850, 4400, 42, 0.18, 410, 2600, 0.6, 1.0);
	b.shaft(3600, 0.36, 4e-5, 128000, 0.05, true, true);
	b.e.drive.lies_along = true;
	b.car(385);
	b.real(2.36, 0.877, 0.316, 5, 0.44); // 290 Nm at 4000, 208 hp at 5600
	return b.done(0.223738, 0.977, 0.5, 0.5446);
}

EngineSpec dancer() {
	Builder b("mitsubishi_lancer_evo", "2.0 turbo, short even pipes and an open three inch exhaust. Hard and metallic");
	b.block(0.085, 0.088, 8.8);
	b.turbo(1.4, 2300, 3700);
	b.revs(1050, 7600);
	b.e.valves = { 338, 594, 120, 384, 9.6, 8.0 };
	b.e.voice.rough_off = 0.2, b.e.voice.missed_off = 0.15, b.e.voice.rattle = 1.3;
	b.turbo_intake();
	b.into_turbo({ 0.36, 0.35, 0.35, 0.36 }, 12.5, 0.35, 9.5);
	b.tail("down", 44.0, 1.7, 0.30, 0.6, 15);
	b.drive(1050, 4300, 46, 0.16, 460, 2900, 0.8, 0.92);
	b.shaft(3700, 0.42, 4.6e-5, 140000, 0.0, true, true);
	b.car(400, { 17.5, 12.6, 9.6, 7.7, 6.2 });
	b.real(1.53, 0.888, 0, 5, 0.52, 2650); // 373 Nm at 3000, 276 hp at 6500
	return b.done(0.712031, 0.955, 1.0, 3.553);
}

EngineSpec stratoast() {
	Builder b("lancia_stratos", "2.4 V6 behind your ears, three carburettors and two short exhausts");
	b.block(0.0925, 0.060, 9.0, { 0, 3, 1, 4, 2, 5 });
	b.revs(1100, 8600);
	b.e.valves = { 322, 604, 112, 394, 9.4, 7.6 };
	b.e.voice.rough_off = 0.2, b.e.voice.missed_off = 0.08, b.e.voice.rasp = 0.05;
	b.trumpets(0.8, 0.05, 0.16, 12.0, 0.14, 14.0, 0.55 * 0.35);
	for (int bank = 0; bank < 2; bank++) {
		const std::string y = bank ? "right" : "left";
		b.vol(y, 0.18);
		for (int c = 0; c < 3; c++)
			b.primary(bank * 3 + c, 0.52 + 0.03 * c + 0.02 * bank, 10.5, y);
		b.tail(y, 22.0, 0.55 + 0.08 * bank, 0.30, 0.35, 11);
	}
	b.drive(1100, 6700, 72, 0.13, 500, 2950, 0.65, 0.96);
	b.car(335, { 19.0, 13.4, 10.1, 8.0, 6.1 }, 8600, 7800, 6100);
	b.real(2.51, 1.23, 0.245, 5, 0.38); // 226 Nm at 4000, 187 hp at 7000
	return b.done(2.42803, 1.29, 0.6, 3.708);
}

// The Celica's and the MR2's engine. Only the pipes differ.
void toyota(Builder &b) {
	b.block(0.086, 0.086, 8.5);
	b.turbo(1.0, 2500, 3900);
	b.revs(900, 7300);
	b.e.valves = { 340, 590, 124, 382, 9.0, 7.4 };
	b.e.voice.rough = 0.045, b.e.voice.rough_off = 0.16, b.e.voice.missed_off = 0.1, b.e.voice.rattle = 1.1;
}

EngineSpec celery() {
	Builder b("toyota_celica_gt_four", "2.0 twin entry turbo and a long exhaust. Smooth, with a hollow growl");
	toyota(b);
	b.turbo_intake();
	b.into_turbo({ 0.44, 0.34, 0.36, 0.46 }, 11.5, 0.45, 8.5);
	b.tail("down", 34.0, 1.9, 0.45, 0.8, 30, 2.0);
	b.drive(900, 4600, 42, 0.19, 420, 2650, 0.65, 1.0);
	b.shaft(3900, 0.35, 4.4e-5, 125000, 0.05, false, true);
	b.car(440, { 16.6, 11.8, 8.8, 6.8, 5.6 });
	b.real(2.69, 0.826, 0.15, 5, 0.52); // 304 Nm at 4000, 242 hp at 6000
	return b.done(0.202987, 0.94, 0.6, 0.6524);
}

EngineSpec mister() {
	Builder b("toyota_mr2_turbo", "The engine of the Celery right behind your ears, with a short exhaust");
	toyota(b);
	b.turbo_intake(0.7);
	b.into_turbo({ 0.4, 0.33, 0.34, 0.42 }, 11.5, 0.4, 9.0);
	b.tail("down", 40.0, 1.0, 0.25, 0.4, 20);
	b.drive(950, 4600, 42, 0.17, 430, 2700, 0.7, 0.95);
	b.shaft(3800, 0.35, 4.2e-5, 125000, 0.05, true, false);
	b.car(430, { 16.8, 11.8, 8.8, 6.9, 5.5 }, 7600, 6900, 5200);
	b.real(2.51, 0.815, 0.0898, -0.82, 0.54); // 304 Nm at 4000, 242 hp at 6000
	return b.done(0.389701, 0.964, 0.8, 1.778);
}

EngineSpec porkchop() {
	Builder b("porsche_944", "2.5 with four huge cylinders and balance shafts. Deep, dry and smooth");
	b.block(0.100, 0.0789, 10.2);
	b.revs(850, 6700);
	b.e.valves = { 344, 588, 128, 380, 9.6, 7.4 };
	b.e.voice.rough = 0.045, b.e.voice.rasp = 0.05;
	b.open_intake(1.1, 0.42, 9.0, 0.5, 40);
	b.vol("outer", 0.15);
	b.vol("inner", 0.15);
	b.primaries(13.0, { { 0.50, "outer" }, { 0.46, "inner" }, { 0.46, "inner" }, { 0.50, "outer" } });
	b.vol("join", 0.25, WARM);
	b.pipe(0.55, 18.0, "outer", "join");
	b.pipe(0.55, 18.0, "inner", "join");
	b.tail("join", 28.0, 1.6, 0.45, 0.8, 36, 3.0);
	b.drive(850, 3900, 36, 0.22, 390, 2400, 0.2, 1.05);
	b.e.drive.hard_limiter = false, b.e.drive.lies_along = true;
	b.car(395, { 16.5, 11.6, 8.7, 6.8, 5.3 }, 7000, 6400, 4700);
	b.real(3.6, 1.07, 1, 5, 0.6); // 210 Nm at 4500, 158 hp at 5900
	return b.done(0.20661, 0.823, 0.15, 0.5461);
}

EngineSpec bull() {
	Builder b("red_bull_rb1", "3.0 V10 to 19000 with two open pipes");
	b.block(0.097, 0.0405, 12.5, { 0, 5, 1, 6, 2, 7, 3, 8, 4, 9 });
	b.revs(4000, 19000);
	b.e.valves = { 318, 622, 104, 404, 17.0, 13.5 };
	b.e.voice.rough = 0.03, b.e.voice.rough_off = 0.15, b.e.voice.missed_off = 0.1, b.e.voice.rattle = 0.4, b.e.voice.rasp = 0;
	b.e.block.strength = { 1.03, 0.95, 1.04, 0.98, 1.02, 0.94, 1.05, 0.99, 1.0, 0.97 };
	b.trumpets(1.6, 0.04, 0.08, 19.0, 0.10, 21.0, 0.35 * 0.5);
	for (int bank = 0; bank < 2; bank++) {
		const std::string y = bank ? "right" : "left";
		b.vol(y, 0.12);
		for (int c = 0; c < 5; c++)
			b.primary(bank * 5 + c, 0.45 + 0.012 * c, 15.5, y);
		b.open(0.62 + 0.03 * bank, 40.0, y, 0.8);
	}
	b.drive(1650, 10000, 86, 0.08, 950, 3600, 0.45, 0.9);
	b.e.drive.valve_flow = 0.45, b.e.drive.lies_along = true;
	b.e.drive.wheel_radius_m = 0.36;
	b.car(330, { 23.0, 16.6, 12.4, 9.4, 7.2 }, 11000, 10200, 7600);
	b.real(3.6, 1.8, 0.75, -54, 0.43); // 370 Nm at 15500, 900 hp at 18000. Set by hand, so that its cams still matter
	return b.done(10.99, 0.666, 0.4, 38.69);
}

EngineSpec sheep() {
	Builder b("jeep_willys", "The 2.2 with side valves of an old jeep. Slow, soft bangs through a thin pipe");
	b.block(0.0794, 0.1111, 6.5);
	b.revs(650, 4300);
	b.e.valves = { 351, 590, 133, 372, 6.2, 5.2 };
	b.e.voice.rough = 0.07, b.e.voice.rough_off = 0.22, b.e.voice.missed_off = 0.08, b.e.voice.rattle = 2.4;
	b.open_intake(0.8, 0.22, 2.5, 0.25, 16);
	b.vol("manifold", 1.3);
	b.primaries(9.0, { { 0.20, "manifold" }, { 0.10, "manifold" }, { 0.10, "manifold" }, { 0.20, "manifold" } });
	b.tail("manifold", 12.5, 1.1, 0.40, 0.9, 18, 2.5);
	b.drive(650, 2200, 21, 0.34, 300, 1850, 0.1, 1.2);
	b.e.drive.valve_flow = 0.46, b.e.drive.hard_limiter = false, b.e.drive.lies_along = true;
	b.e.drive.wheel_radius_m = 0.39;
	b.car(430, { 22.0, 15.5, 11.6, 9.0, 7.4 }, 6000, 4300, 2900);
	b.real(3.6, 0.941, 1, 5, 0.46); // 142 Nm at 2000, 60 hp at 4000
	return b.done(0.13254, 1.02, 0.25, 0.2698);
}

// The last two only drive enemies, so engine_presets.gd doesn't have them. Their drivetrain numbers
// are an estimate from what they are built like.
EngineSpec gunk() {
	Builder b("gunk", "What is left of an engine full of gunk: one cylinder hardly fires and the pipe is torn off");
	b.block(0.088, 0.096, 8.0);
	b.revs(700, 5600);
	b.e.voice.rough = 0.22, b.e.voice.rough_off = 0.35, b.e.voice.missed_off = 0.3, b.e.voice.rattle = 2.5;
	b.e.block.strength = { 1.0, 0.8, 1.1, 0.25 };
	b.open_intake(1.0, 0.25, 4.0, 0.3, 20);
	b.vol("manifold", 1.0);
	b.primaries(10.0, { { 0.32, "manifold" }, { 0.18, "manifold" }, { 0.12, "manifold" }, { 0.26, "manifold" } });
	b.tail("manifold", 20.0, 0.6, 0.30, 0.5, 6, 1.5);
	b.drive(700, 3000, 32, 0.26, 310, 2100, 0.4, 1.0);
	b.car(170, { 17.0, 12.0, 9.0, 7.2, 6.0 }, 5600, 5100, 3950);
	return b.done(0.353376, 1.01, 0.2, 0.9941);
}

EngineSpec boss() {
	Builder b("boss", "A mine truck: 15 litres of V8 diesel");
	// Cross plane crank, so each side bangs unevenly.
	b.block(0.130, 0.142, 15.0, { 0, 7, 3, 2, 5, 4, 6, 1 });
	b.e.block.diesel = true;
	b.turbo(1.3, 900, 1500);
	b.revs(480, 2300);
	b.e.valves = { 344, 584, 130, 376, 22.0, 18.0 };
	b.e.voice.rough = 0.04, b.e.voice.rough_off = 0.12, b.e.voice.rattle = 3.0;
	b.turbo_intake(2.5);
	for (int bank = 0; bank < 2; bank++) {
		const std::string side = bank ? "_right" : "_left";
		b.vol("manifold" + side, 1.5);
		b.vol("down" + side, 1.5, WARM);
		for (int c = 0; c < 4; c++)
			b.primary(bank * 4 + c, 0.2 + 0.16 * c, 26.0, "manifold" + side);
		b.gap("manifold" + side, "down" + side, 14.0);
		b.open(2.6 + 0.1 * bank, 90.0, "down" + side, 0.8);
	}
	b.drive(480, 1300, 32, 2.6, 250, 1200, 0, 7.0);
	b.shaft(1500, 0.5, 9.0e-4, 80000, 0.05, false, false);
	DriveSpec &d = b.e.drive;
	d.lies_along = true;
	d.hard_limiter = false;
	d.reverse_ratio = 38;
	d.wheel_radius_m = 0.7;
	d.clutch_nm = 4200;
	b.car(2600, { 40.0, 24.0, 15.0, 9.5, 6.0 }, 2300, 2100, 1600);
	b.real(1, 1.14, 0, -30, 0.235, 1000); // 2500 Nm at 1200, 500 hp at 1800
	return b.done(3.45168, 0.862, 0, 4.537);
}

// Not from Gunkride. The first turbo of the second generation, 1987 and 1988: its port timing, compression
// and boost are from Mazda's training manual for it, and the gears from its data sheet.
EngineSpec fc() {
	Builder b("mazda_rx7_fc", "1.3 turbo rotary: two rotors, no pistons or valves, and a bang every half turn of the shaft");
	b.block(0, 0, 8.5, { 0, 3, 1, 4, 2, 5 });
	b.e.block.set_rotors(2, 0.105, 0.015, 0.080);
	b.e.block.strength = { 1.02, 0.96, 1.03, 0.98, 1.04, 0.95 };
	b.turbo(0.45, 1800, 3300);
	b.revs(750, 7000);
	// In turns of its shaft: the intake opens 32 degrees after the top and closes 50 after the bottom, the
	// exhaust opens 75 before the bottom and closes 48 after the top. How wide the ports are is an estimate.
	b.e.valves = { 360 + 32 / 1.5, 540 + 50 / 1.5, 180 - 75 / 1.5, 360 + 48 / 1.5, 10.0, 9.0 };
	b.e.voice.rough = 0.06, b.e.voice.rough_off = 0.2, b.e.voice.missed_off = 0.12, b.e.voice.rattle = 0.5, b.e.voice.rasp = 0.2;
	b.e.voice.valve_noise = 0, b.e.voice.hiss_tail = 0.1;
	b.turbo_intake();
	b.e.intake.runner_cm2 = 13, b.e.intake.runner_m = 0.35;
	// Each rotor has one exhaust port and its own way into the turbo.
	b.vol("port_front", 0.04);
	b.vol("port_back", 0.04);
	for (int side = 0; side < 6; side++)
		b.primary(side, 0.08, 11.0, side < 3 ? "port_front" : "port_back");
	b.vol("front", 0.1);
	b.vol("back", 0.1);
	b.pipe(0.16, 13.0, "port_front", "front");
	b.pipe(0.16, 13.0, "port_back", "back");
	b.vol("down", 0.6, WARM);
	b.gap("front", "down", 4.8);
	b.gap("back", "down", 4.8);
	b.gap("front", "back", 1.5);
	// One pipe to the back of the car, and there a silencer on each side.
	b.vol("split", 0.15, WARM);
	b.pipe(2.3, 30.0, "down", "split");
	b.tail("split", 14.0, 0.45, 0.30, 0.25, 3);
	b.tail("split", 14.0, 0.50, 0.30, 0.25, 3);
	// The drivetrain's own numbers are an estimate, except for the gears.
	b.drive(750, 4800, 20, 0.15, 380, 2700, 0.7, 1.05);
	b.shaft(3700, 0.36, 4.4e-5, 110000, 0.05, false, false);
	b.e.drive.wheel_radius_m = 0.316, b.e.drive.reverse_ratio = 14.3;
	b.car(248, { 14.28, 8.26, 5.70, 4.10, 3.12 }, 7000, 6700, 4300);
	b.real(2.6, 1.02, 0.384, 0.663, 0.505, 3395); // 248 Nm at 3500, 182 hp at 6500
	return b.done(0.118758, 0.942, 0.6, 0.2685);
}

// Not from Gunkride. The sedan of 2002 to 2004 with the M 271.946: bore, stroke, compression, gears and weight
// are from Mercedes-Benz's public archive. The pressure is what owners say they measure.
EngineSpec kompressor() {
	Builder b("mercedes_c180_kompressor", "1.8 four with a belt driven supercharger: pulls from low revs, and is quiet and civil behind its silencer");
	b.block(0.082, 0.085, 10.2);
	b.turbo(0.42, 120, 2100);
	b.e.turbo.kind = Charger::Roots;
	b.revs(750, 6000);
	// Its intake camshaft can turn, so these are a middle way. Estimate, as are the pipes.
	b.e.valves = { 346, 580, 132, 372, 8.6, 6.8 };
	b.e.voice.rough = 0.03, b.e.voice.rough_off = 0.1, b.e.voice.missed_off = 0.02, b.e.voice.rattle = 0.7;
	b.e.voice.hiss_tail = 0.012;
	b.turbo_intake();
	b.vol("manifold", 0.45);
	b.primaries(10.0, { { 0.34, "manifold" }, { 0.26, "manifold" }, { 0.26, "manifold" }, { 0.34, "manifold" } });
	// The catalyst is close to the engine.
	b.vol("cat", 0.8, WARM);
	b.pipe(0.35, 19.0, "manifold", "cat");
	b.tail("cat", 23.0, 1.4, 0.40, 1.0, 20);
	b.drive(750, 4000, 28, 0.17, 400, 2300, 0.05, 1.05);
	b.shaft(2400, 0.25, 4.4e-5, 13500, 0, false, false);
	b.e.drive.lies_along = true;
	b.e.drive.wheel_radius_m = 0.31, b.e.drive.reverse_ratio = 9.67, b.e.drive.clutch_nm = 400;
	// The five speed automatic. When it shifts, and how long it takes, is an estimate.
	b.car(220, { 12.13, 7.43, 4.57, 3.07, 2.55 }, 6000, 5700, 4200);
	b.e.drive.calm_up_rpm = 2100, b.e.drive.calm_down_rpm = 1600, b.e.drive.shift_time_s = 0.3;
	b.real(3.6, 1, 0.417, -24.2, 0.38); // 220 Nm from 2500 to 4200, 143 hp at 5200
	return b.done(0.104881, 0.942, 0.05, 0.6867);
}

// Not from Gunkride. The RS13 of a friend of Jax, with the CA18DET. Bore, stroke, compression, weight and tyres are from its
// data sheet, the gears from a list of Nissan's European gearboxes, and the valve timing is what owners give for the
// standard camshafts. Its owner has put another exhaust on it: a wide pipe, one big silencer that the gas goes
// straight through, and a wide tip. The pipes follow what that looks and sounds like in videos of it. The turbo
// and the rest are standard here.
EngineSpec silvia() {
	Builder b("nissan_200sx", "1.8 turbo four with a wide exhaust and one straight silencer: a deep, uneven burble that gets hollow when it revs");
	b.block(0.083, 0.0836, 8.5);
	b.turbo(0.69, 2000, 3400);
	b.revs(900, 7500);
	b.e.valves = { 360, 600, 116, 364, 8.8, 7.2 };
	b.e.voice.rough = 0.12, b.e.voice.rough_off = 0.36, b.e.voice.missed_off = 0.1;
	b.e.block.strength = { 1.2, 0.65, 1.15, 0.95 }; // It limps like this, at idle and at full gas.
	b.turbo_intake();
	b.into_turbo({ 0.30, 0.22, 0.22, 0.30 }, 10.5, 0.4, 7.2);
	for (ExhaustPart &p : b.e.exhaust)
		if (p.id == "down")
			p.litres = 1.4;
	b.tail("down", 44.0, 3.0, 0.53, 0.9, 20, 20.0);
	b.drive(900, 4700, 38, 0.16, 420, 2650, 0.5, 1.0);
	b.shaft(3500, 0.33, 3.4e-5, 130000, 0.06, true, false);
	b.e.drive.wheel_radius_m = 0.307, b.e.drive.reverse_ratio = 14.3;
	b.car(224, { 14.07, 8.06, 5.33, 3.92, 3.22 }, 7500, 7000, 4600);
	b.real(1.65, 0.899, 0.00394, 5, 0.52); // 224 Nm at 4000, 169 hp at 6400
	return b.done(0.056148, 0.859, 0.6, 0.0992);
}

// Not from Gunkride. The 440 Magnum of the R/T, with the three speed automatic. Bore, stroke, rods, compression, valves,
// camshaft, gears and axle are from what is published about it. How wide its ports flow, and the pipes, are an estimate.
EngineSpec magnum() {
	Builder b("dodge_charger_440", "7.2 V8 with a big carburettor and a pipe for each side: a slow, uneven burble that turns into a roar");
	// Cylinders 1, 3, 5 and 7 are on the left, and they fire 1-8-4-3-6-5-7-2. Its crank has a cross of pins, so
	// each side bangs unevenly.
	b.block(0.1097, 0.09525, 10.1, { 0, 7, 3, 2, 5, 4, 6, 1 });
	b.e.block.rod_ratio = 1.805;
	b.revs(650, 5400);
	// 268 and 284 degrees long, and both open together for 46.
	b.e.valves = { 339, 607, 101, 385, 13.0, 9.0 };
	b.e.voice.rough = 0.06, b.e.voice.rough_off = 0.2, b.e.voice.missed_off = 0.06, b.e.voice.rattle = 1.4;
	b.open_intake(1.0, 0.30, 7.0, 0.20, 70);
	b.e.intake.throttle_cm2 = 50, b.e.intake.runner_cm2 = 15, b.e.intake.plenum_litres = 3.5, b.e.intake.closed_cm2_per_litre = 0.45;
	for (int bank = 0; bank < 2; bank++) {
		const std::string side = bank ? "_right" : "_left";
		b.vol("manifold" + side, 1.0);
		b.vol("down" + side, 0.4, WARM);
		for (int c = 0; c < 4; c++)
			b.primary(bank + 2 * c, 0.42 - 0.10 * c, 14.0, "manifold" + side);
		b.pipe(0.9 + 0.08 * bank, 28.0, "manifold" + side, "down" + side);
	}
	// One stands nearer to the left pipe. Both of them just as loud would sound like an even eight.
	for (int bank = 0; bank < 2; bank++)
		b.tail(bank ? "down_right" : "down_left", 25.0, 0.9 + 0.05 * bank, 0.50, 1.5, 20, 3.0).gain = bank ? 0.35 : 1;
	b.drive(650, 3200, 46, 0.38, 350, 2300, 0.2, 1.1);
	b.e.drive.hard_limiter = false, b.e.drive.lies_along = true;
	b.e.drive.wheel_radius_m = 0.335, b.e.drive.reverse_ratio = 7.11, b.e.drive.clutch_nm = 1000;
	// When it shifts, and how long it takes, is an estimate.
	b.car(542, { 7.91, 4.68, 3.23 }, 5400, 4900, 2600);
	b.e.drive.calm_up_rpm = 1900, b.e.drive.calm_down_rpm = 1100, b.e.drive.shift_time_s = 0.3;
	// Its makers' 375 hp and 480 lb-ft were measured without the car's exhaust, fan and air cleaner. In 1971 they gave
	// this engine's nearly identical successor both ways, 370 and 305 hp, so this one makes about 309 in the car. The
	// torque is an estimate that lost as much.
	b.real(3.6, 0.913, 0.265, -9.08, 0.42); // 542 Nm at 3200, 309 hp at 4600
	return b.done(0.954168, 1.14, 0.3, 1.177);
}

// Not from Gunkride. The Mini of the 1960s as BMC's own team drove it in rallies: a 1275 Cooper S with two bigger SU
// carburettors, the 649 camshaft, a tuned head and a long branch manifold. Motor Sport of March 1967 lists the parts.
// Bore, stroke and valve sizes are from the workshop data, and the valve timing is Kent's for the same camshaft. The
// pipes are an estimate.
EngineSpec mini() {
	Builder b("mini_cooper_s", "1.3 rally four with two carburettors and a wild camshaft: a lumpy idle, a raspy bark out of the side, and gears that whine");
	b.block(0.0706, 0.08128, 11.5);
	b.revs(1100, 7200);
	b.e.valves = { 317, 604, 119, 400, 6.6, 5.0 };
	b.e.voice.rough = 0.055, b.e.voice.rough_off = 0.2, b.e.voice.missed_off = 0.09, b.e.voice.rattle = 1.6, b.e.voice.rasp = 0.06;
	// Two cylinders share each intake port, and the second one to open gets less.
	b.e.block.strength = { 1.04, 0.95, 0.98, 1.03 };
	// A short pipe from two carburettors, which a balance pipe joins, and no air filters.
	b.e.intake = { IntakeKind::Airbox, 22.8, 0.8, 0.17, 8.5, 0.5, 0.5, 0.08, 23.0, 0.75 };
	// The two in the middle share one port and one pipe. The outer ones have their own.
	b.vol("middle", 0.05);
	b.vol("join", 0.15, WARM);
	b.primaries(8.5, { { 0.62, "join" }, { 0.07, "middle" }, { 0.07, "middle" }, { 0.62, "join" } });
	b.pipe(0.55, 10.0, "middle", "join");
	// It comes out at the side of the car, behind one small silencer.
	b.tail("join", 15.5, 1.0, 0.35, 0.45, 12);
	b.drive(1100, 5000, 81, 0.10, 520, 2900, 0.65, 0.95);
	b.e.drive.wheel_radius_m = 0.25, b.e.drive.reverse_ratio = 13.2, b.e.drive.clutch_nm = 240;
	b.e.drive.straight_gears = true;
	b.car(117, { 10.63, 7.12, 5.19, 4.13 }, 7200, 6900, 4700);
	b.real(3.6, 1.06, 0.368, -17.3, 0.4); // 117 Nm at 5000, 99 hp at 6500
	return b.done(1.19865, 1.44, 0.7, 1.61);
}

// Not from Gunkride, and not from this world either: the engine of the Aris Reprieve, the made up car of a friend of Jax, in a game of his
// own. It was to beat every car that one can drive on a road, with eight cylinders and high revs. What it is made of
// doesn't exist, but its gas behaves like any other: it works its pistons less hard than the turbo engines of Formula 1 did
// in 1986, and they move a seventh faster than those of 2006.
EngineSpec reprieve() {
	Builder b("aris_reprieve", "4.0 V8 to 14000 with two turbos: uneven bangs on each side, so it growls through its scream");
	// The crank of an American V8: each side bangs unevenly, which burbles at idle and growls above it. A flat one was too
	// smooth beside the sounds that this car had in the game before.
	b.block(0.100, 0.0635, 9.5, { 0, 1, 3, 2, 5, 4, 6, 7 });
	b.e.block.vee = 90;
	b.e.block.rod_ratio = 1.9;
	b.e.block.strength = { 1.04, 0.95, 1.05, 0.96, 1.02, 0.93, 1.05, 0.98 };
	b.turbo(3.2, 3000, 5500);
	b.e.turbo.shafts = 2, b.e.turbo.size = 0.8, b.e.turbo.vent = Vent::Recirculating; // An open one sighed at every shift.
	b.revs(1900, 14000);
	b.e.valves = { 326, 610, 110, 396, 15.5, 12.5 };
	// It never misses a bang, because each of those crackles at idle.
	b.e.voice.rough = 0.05, b.e.voice.rough_off = 0.06, b.e.voice.missed_off = 0, b.e.voice.rattle = 1, b.e.voice.rasp = 0.1;
	// Rough and bright from its bangs and its parts, and not from hiss.
	b.e.voice.bite = 2.5, b.e.voice.rush = 0.4, b.e.voice.valve_noise = 0.12;
	b.turbo_intake(0.9);
	b.e.intake.throttle_cm2 = 90, b.e.intake.runner_m = 0.16, b.e.intake.runner_cm2 = 20;
	for (int bank = 0; bank < 2; bank++) {
		const std::string side = bank ? "_right" : "_left";
		b.vol("manifold" + side, 0.35);
		b.vol("down" + side, 2.5, WARM);
		for (int c = 0; c < 4; c++)
			b.primary(bank + 2 * c, 0.36 + 0.015 * c, 15.5, "manifold" + side);
		b.gap("manifold" + side, "down" + side, 36.0);
	}
	// So wide that the gas hardly hisses in it. In a short silencer the sharp edge of each bang comes straight out, and
	// then it crackles at idle. One stands nearer than the other, or their uneven bangs would add up to an even eight.
	for (int bank = 0; bank < 2; bank++)
		b.tail(bank ? "down_right" : "down_left", 300.0, 0.55 + 0.04 * bank, 0.70, 0.35, 8).gain = bank ? 0.35 : 1;
	// A light flywheel would jump between the cuts of the limiter, and too little water makes it knock and miss.
	b.drive(1900, 9000, 60, 0.38, 850, 4600, 0.55, 3.0);
	b.shaft(5500, 0.3, 3.0e-4, 150000, 0, false, true);
	b.e.drive.lies_along = true, b.e.drive.straight_gears = true;
	b.e.drive.wheel_radius_m = 0.36, b.e.drive.reverse_ratio = 16, b.e.drive.clutch_nm = 3600;
	// The first gear is for sand and mud, and the last for 650 km/h.
	b.car(2300, { 16.0, 11.6, 8.6, 6.5, 5.0, 3.8, 2.9 }, 14000, 13500, 9800);
	b.e.drive.shift_time_s = 0.05;
	b.real(3.6, 1.26, 0.6, -25, 0.5, 5500); // 3500 hp at 13500. Set by hand
	return b.done(7.07791, 0.992, 0.55, 19.06);
}

const std::vector<std::pair<std::string, std::function<EngineSpec()>>> &all() {
	static const std::vector<std::pair<std::string, std::function<EngineSpec()>>> presets = {
		{ "lancia_delta_integrale", dealta }, { "volvo_240_turbo", bolbo }, { "nissan_primera", primavera }, { "nissan_laurel_c33", floral },
		{ "subaru_impreza_wrx", wrz }, { "mitsubishi_lancer_evo", dancer }, { "lancia_stratos", stratoast }, { "toyota_celica_gt_four", celery },
		{ "toyota_mr2_turbo", mister }, { "porsche_944", porkchop }, { "red_bull_rb1", bull }, { "jeep_willys", sheep },
		{ "gunk", gunk }, { "boss", boss }, { "mazda_rx7_fc", fc }, { "mercedes_c180_kompressor", kompressor },
		{ "nissan_200sx", silvia }, { "dodge_charger_440", magnum }, { "mini_cooper_s", mini }, { "aris_reprieve", reprieve },
	};
	return presets;
}

} // namespace

const std::vector<std::string> &preset_names() {
	static const std::vector<std::string> names = [] {
		std::vector<std::string> list;
		for (const auto &each : all())
			list.push_back(each.first);
		return list;
	}();
	return names;
}

// What Gunkride calls them. These still work, so that a car of the game finds its engine.
static const std::pair<const char *, const char *> GAME_NAMES[] = {
		{ "lunchia_dealta", "lancia_delta_integrale" },
		{ "bolbo_204", "volvo_240_turbo" },
		{ "missin_primavera", "nissan_primera" },
		{ "missin_floral", "nissan_laurel_c33" },
		{ "sobaru_wrz", "subaru_impreza_wrx" },
		{ "mishibishi_dancer", "mitsubishi_lancer_evo" },
		{ "lunchia_stratoast", "lancia_stratos" },
		{ "celery_gt_two", "toyota_celica_gt_four" },
		{ "mister_two", "toyota_mr2_turbo" },
		{ "porkchop_494", "porsche_944" },
		{ "bread_bull", "red_bull_rb1" },
		{ "sheep_woolly", "jeep_willys" }
};

bool find_preset(const std::string &asked, EngineSpec &to) {
	std::string name = asked;
	for (const auto &[game, real] : GAME_NAMES)
		if (asked == game)
			name = real;
	for (const auto &each : all())
		if (each.first == name) {
			to = each.second();
			return true;
		}
	return false;
}

const char *preset_title(const std::string &name) {
	static const std::map<std::string, const char *> titles = {
		{ "lancia_delta_integrale", "Lancia Delta Integrale, 2.0 turbo" },
		{ "volvo_240_turbo", "Volvo 240 Turbo, 2.1" },
		{ "nissan_primera", "Nissan Primera, 2.0" },
		{ "nissan_laurel_c33", "Nissan Laurel C33, 2.0 turbo six" },
		{ "subaru_impreza_wrx", "Subaru Impreza WRX, 2.0 turbo" },
		{ "mitsubishi_lancer_evo", "Mitsubishi Lancer Evo, 2.0 turbo" },
		{ "lancia_stratos", "Lancia Stratos, 2.4 V6" },
		{ "toyota_celica_gt_four", "Toyota Celica GT-Four, 2.0 turbo" },
		{ "toyota_mr2_turbo", "Toyota MR2 Turbo, 2.0" },
		{ "porsche_944", "Porsche 944, 2.5" },
		{ "red_bull_rb1", "Red Bull RB1, 3.0 V10" },
		{ "jeep_willys", "Jeep Willys, 2.2 side valve" },
		{ "mazda_rx7_fc", "Mazda RX-7 FC, 1.3 turbo rotary" },
		{ "mercedes_c180_kompressor", "Mercedes C 180 Kompressor, 1.8" },
		{ "nissan_200sx", "Nissan 200SX, 1.8 turbo" },
		{ "dodge_charger_440", "Dodge Charger R/T 1969, 7.2 V8" },
		{ "mini_cooper_s", "Mini Cooper S rally car, 1.3" },
		{ "aris_reprieve", "Aris Reprieve, 4.0 twin turbo V8" },
		{ "gunk", "Gunk, a wreck" },
		{ "boss", "Boss, truck diesel" },
	};
	const auto found = titles.find(name);
	return found == titles.end() ? name.c_str() : found->second;
}

double car_mass_kg(const std::string &name) {
	static const std::map<std::string, double> heavy = { { "boss", 8000 }, { "red_bull_rb1", 650 }, { "jeep_willys", 1050 }, { "lancia_stratos", 980 }, { "mazda_rx7_fc", 1290 }, { "mercedes_c180_kompressor", 1475 }, { "nissan_200sx", 1220 }, { "dodge_charger_440", 1725 }, { "mini_cooper_s", 700 }, { "aris_reprieve", 1200 } };
	const auto found = heavy.find(name);
	return found == heavy.end() ? 1250 : found->second;
}

} // namespace ngen
