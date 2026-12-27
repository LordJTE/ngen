#include "topology.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <map>
#include <set>
#include <sstream>

#include <nlohmann/json.hpp>

#include "live_core.h"
#include "parallel.hpp"

namespace ngen {

// The solver's Telemetry makes room for this many, and no engine here has more.
static constexpr int MOST_CYLINDERS = 16;

double EngineSpec::litres() const {
	// The short pi is what engines.py uses, and the recipes have to be the same.
	const double all = 3.14159 / 4 * (block.bore * block.bore) * block.stroke * cylinders() * 1000;
	return block.rotors > 0 ? all * turns() : block.two_stroke ? 2 * all : all;
}

double EngineSpec::sold_litres() const {
	return block.rotors > 0 || block.two_stroke ? litres() / 2 : litres();
}

// How much one side of a rotor sweeps, in cubic metres.
static double rotor_sweep(const BlockSpec &b) {
	return 3 * std::sqrt(3.0) * b.eccentricity * b.rotor_radius * b.rotor_width;
}

void BlockSpec::set_rotors(int count, double radius, double off_centre, double width) {
	rotors = count;
	rotor_radius = radius, eccentricity = off_centre, rotor_width = width;
	bore = std::sqrt(4 / 3.14159265 * std::sqrt(3.0) * radius * width);
	stroke = 3 * off_centre;
	// The room beside a rotor grows and shrinks as a pure sine. That is a piston on an endless conrod, and
	// this one is long enough for it.
	rod_ratio = 20;
}

// --- Recipe ------------------------------------------------------------------------------------

namespace {

// As short as it can be without losing anything, and never with a comma from the locale.
std::string text_of(double number) {
	char buffer[40];
	return std::string(buffer, std::to_chars(buffer, buffer + sizeof buffer, number).ptr);
}

std::string text_of(double number, int digits) {
	char buffer[40];
	return std::string(buffer, std::to_chars(buffer, buffer + sizeof buffer, number, std::chars_format::general, digits).ptr);
}

// Collects volumes, pipes and gaps, like Net in engines.py.
class Net {
public:
	std::string vol(double litres, double kelvin = HOT, double walls = 30) {
		line({ "vol", text_of(litres), text_of(kelvin), text_of(walls) });
		// Bangs go off in the first pipe that isn't glowing any more, or else in the hot one.
		if (kelvin == WARM && first_warm < 0)
			first_warm = volumes;
		if (kelvin == HOT)
			last_hot = volumes;
		return "v" + std::to_string(volumes++);
	}
	std::string air(double bar, double kelvin) {
		line({ "air", text_of(bar * 1e5), text_of(kelvin) });
		return "v" + std::to_string(volumes++);
	}
	void pipe(double metres, double cm2, const std::string &a, const std::string &b, double kelvin = HOT, double rub = 0.012, double soak = 0) {
		line({ "pipe", text_of(metres), text_of(cm2), text_of(kelvin), text_of(rub), text_of(soak), a, b });
	}
	void gap(const std::string &a, const std::string &b, double closed, double open) {
		line({ "gap", a.substr(1), b.substr(1), text_of(closed), text_of(open) });
	}
	void reed(const std::string &a, const std::string &b, double cm2) {
		line({ "reed", a.substr(1), b.substr(1), text_of(cm2) });
	}
	std::string room_under(int cylinder, double litres, double kelvin) {
		line({ "case", text_of(litres), text_of(kelvin), "20", std::to_string(cylinder) });
		return "v" + std::to_string(volumes++);
	}
	std::string out(double gain) {
		outs.push_back(gain);
		return "o" + std::to_string(outs.size() - 1);
	}
	void line(std::initializer_list<std::string> words) {
		bool first = true;
		for (const std::string &word : words) {
			if (!first)
				text += ' ';
			text += word;
			first = false;
		}
		text += '\n';
	}

	std::string text;
	std::vector<double> outs;
	int volumes = 0, first_warm = -1, last_hot = -1;
};

// The way through the housing, from the pipe to the rotor.
constexpr double ROTOR_PORT_M = 0.08;
// The tip of a rotor uncovers a port within about a tenth of the time that it stays open, much quicker
// than a cam lifts a valve.
constexpr const char *ROTOR_SNAP = "6";

// A two stroke. The mixture goes through leaf valves under the piston, and from there up into the cylinder. One
// without a crankcase for that has a blower, which pushes the air straight in.
void add_ports(Net &net, const EngineSpec &e) {
	const IntakeSpec &in = e.intake;
	const int count = e.cylinders();
	const bool turbo = in.kind == IntakeKind::Turbo, trumpets = in.kind == IntakeKind::Trumpets;
	const double closed = in.closed_cm2_per_litre * e.litres(), swept = e.litres() / 2 / count;
	std::string room;
	for (int c = 0; c < count; c++) {
		if (trumpets || c == 0) {
			const std::string mouth = turbo ? net.air(1.0 + e.turbo.boost_bar, 320) : net.vol(in.box_litres, 300, 5);
			room = net.vol(in.plenum_litres, turbo ? 320 : 310, 5);
			net.gap(mouth, room, trumpets ? closed / count : closed, in.throttle_cm2);
			if (!turbo)
				net.pipe(in.mouth_m, in.mouth_cm2, mouth, net.out(in.gain), 300);
		}
		std::string from = room;
		if (e.block.crankcase > 0) {
			from = net.room_under(c, swept / (e.block.crankcase - 1), 350);
			net.reed(room, from, in.runner_cm2);
		}
		net.line({ "ports", std::to_string(c), from.substr(1) });
	}
}

void add_intake(Net &net, const EngineSpec &e) {
	if (e.block.two_stroke)
		return add_ports(net, e);
	const IntakeSpec &in = e.intake;
	const int count = e.cylinders();
	const double closed = in.closed_cm2_per_litre * e.litres();
	if (e.block.rotors > 0) {
		// The three sides of a rotor take turns at the same ports, at the end of the same pipe.
		const bool turbo = in.kind == IntakeKind::Turbo;
		const std::string source = turbo ? net.air(1.0 + e.turbo.boost_bar, 320) : net.vol(in.box_litres, 300, 5);
		const std::string plenum = net.vol(in.plenum_litres, turbo ? 320 : 310, 5);
		net.gap(source, plenum, closed, in.throttle_cm2);
		for (int r = 0; r < e.block.rotors; r++) {
			const std::string port = net.vol(0.1, 330, 5);
			net.pipe(in.runner_m, in.runner_cm2, plenum, port, 330);
			for (int side = 0; side < 3; side++)
				net.pipe(ROTOR_PORT_M, in.runner_cm2, port, "i" + std::to_string(3 * r + side), 330);
		}
		if (!turbo)
			net.pipe(in.mouth_m, in.mouth_cm2, source, net.out(in.gain), 300);
		return;
	}
	if (in.kind == IntakeKind::Trumpets) {
		for (int c = 0; c < count; c++) {
			const std::string port = net.vol(in.plenum_litres, 310, 5), mouth = net.vol(in.box_litres, 300, 5);
			net.pipe(in.runner_m, in.runner_cm2, port, "i" + std::to_string(c), 320);
			net.gap(mouth, port, closed / count, in.throttle_cm2);
			net.pipe(in.mouth_m, in.mouth_cm2, mouth, net.out(in.gain), 300);
		}
		return;
	}
	const bool turbo = in.kind == IntakeKind::Turbo;
	const std::string before = turbo ? net.air(1.0 + e.turbo.boost_bar, 320) : "";
	const std::string plenum = net.vol(in.plenum_litres, turbo ? 320 : 310, 5);
	const std::string source = turbo ? before : net.vol(in.box_litres, 300, 5);
	net.gap(source, plenum, closed, in.throttle_cm2);
	for (int c = 0; c < count; c++)
		net.pipe(in.runner_m, in.runner_cm2, plenum, "i" + std::to_string(c), turbo ? 330 : 320);
	if (!turbo)
		net.pipe(in.mouth_m, in.mouth_cm2, source, net.out(in.gain), 300);
}

void add_exhaust(Net &net, const EngineSpec &e) {
	std::map<std::string, std::string> at;
	for (const ExhaustPart &part : e.exhaust) {
		switch (part.kind) {
			case ExhaustPart::Volume:
				at[part.id] = net.vol(part.litres, part.kelvin, part.walls);
				break;
			case ExhaustPart::Primary:
				net.pipe(part.metres, part.cm2, "e" + std::to_string(part.cylinder), at[part.to], part.kelvin, part.rub, part.soak);
				break;
			case ExhaustPart::Pipe:
				net.pipe(part.metres, part.cm2, at[part.from], at[part.to], part.kelvin, part.rub, part.soak);
				break;
			case ExhaustPart::Gap:
				net.gap(at[part.from], at[part.to], part.cm2, part.cm2);
				break;
			case ExhaustPart::Tail: {
				const double joint = std::max(part.cm2 * 0.012, 0.15);
				const std::string x = net.vol(joint, WARM);
				net.pipe(part.metres, part.cm2, at[part.from], x, WARM);
				std::string y = net.vol(joint + part.chamber_litres, COOL);
				net.pipe(part.box_m, part.cm2 * 1.15, x, y, COOL, 0.02, part.wool);
				if (part.second_m > 0) {
					const std::string z = net.vol(part.second_litres, COOL);
					net.pipe(part.second_m, part.cm2, y, z, COOL);
					y = z;
				}
				net.pipe(part.after_m, part.cm2, y, net.out(part.gain), COOL);
				break;
			}
			case ExhaustPart::Chamber: {
				// Widening sucks the cylinder empty, and narrowing throws back the fresh mixture that came along.
				const double all = part.metres + part.after_m + part.box_m, chamber = part.metres / all, box = (part.metres + part.after_m) / all;
				const double silencer = part.end_cm2 * 1.5;
				std::string points;
				for (const auto &[at_, cm2] : { std::pair{ 0.0, part.cm2 }, { 0.30, 1.25 * part.cm2 }, { 0.64, part.belly * part.cm2 }, { 0.78, part.belly * part.cm2 }, { 1.0, part.end_cm2 } })
					points += text_of(at_ * chamber) + " " + text_of(cm2) + " ";
				points += text_of(box) + " " + text_of(part.end_cm2) + " " + text_of(box + 0.02) + " " + text_of(silencer) + " 1 " + text_of(silencer);
				net.line({ "horn", text_of(all), text_of(part.kelvin), text_of(part.rub), text_of(part.wool), text_of(box), "e" + std::to_string(part.cylinder), net.out(part.gain), points });
				break;
			}
			case ExhaustPart::Open:
				net.pipe(part.metres, part.cm2, at[part.from], net.out(part.gain), part.kelvin, part.rub, part.soak);
				break;
		}
	}
}

} // namespace

std::string make_recipe(const EngineSpec &e) {
	if (!e.raw_recipe.empty())
		return e.raw_recipe;
	const BlockSpec &b = e.block;
	const ValveSpec &v = e.valves;
	const VoiceSpec &s = e.voice;
	const double parts = std::sqrt(s.rattle);
	Net net;
	net.line({ "engine", text_of(b.bore), text_of(b.stroke), text_of(b.rod_ratio), text_of(b.compression), b.diesel ? "1" : "0" });
	net.line({ "valves", text_of(v.intake_opens), text_of(v.intake_closes), text_of(v.exhaust_opens), text_of(v.exhaust_closes), text_of(v.intake_cm2), text_of(v.exhaust_cm2) });
	if (b.rotors > 0) {
		// A port in the housing is wide open as soon as the tip of the rotor has passed it.
		net.line({ "turns", text_of(e.turns()) });
		net.line({ "snap", ROTOR_SNAP });
	}
	if (b.two_stroke) {
		net.line({ "strokes", "2" });
		if (b.crankcase > 0) // The edge of the piston opens a square hole, quicker than a cam does.
			net.line({ "snap", "1.6" });
	}
	net.line({ "luck", text_of(s.rough), text_of(s.rough_off), text_of(s.missed_off) });
	net.line({ "hiss", text_of(s.hiss_valves), text_of(s.hiss_tail) });
	net.line({ "revs", text_of(e.idle_rpm), text_of(e.redline_rpm), text_of(e.turbo.from_rpm), text_of(e.turbo.full_rpm) });
	net.line({ "sound", text_of(s.metal * parts, 4), text_of(s.walls), text_of(s.valve_noise * parts, 4), text_of(s.rasp),
			text_of(s.top > 0 ? s.top : 1.0, 6), text_of(s.trim, 3) });
	std::vector<double> at(b.fires.size());
	double now = 0;
	for (size_t i = 0; i < b.fires.size(); i++) {
		at[b.fires[i]] = now;
		now += b.gaps.empty() ? e.cycle() / b.fires.size() : b.gaps[i];
	}
	for (size_t c = 0; c < at.size(); c++)
		net.line({ "cyl", text_of(at[c]), text_of(c < b.strength.size() ? b.strength[c] : 1.0) });
	add_intake(net, e);
	add_exhaust(net, e);
	for (double gain : net.outs)
		net.line({ "out", text_of(gain) });
	net.line({ "pops", text_of(s.pops), std::to_string(net.first_warm >= 0 ? net.first_warm : net.last_hot) });
	return net.text;
}

// Works on the text, so that it does the same to a recipe that somebody else wrote.
static std::string corrected(const EngineSpec &spec, bool lucky) {
	DynoSpec d = spec.dyno;
	if (lucky) {
		// Some engines needed more than any real one has to get their power on the dyno. That is fine for
		// a number, but the ear hears it as hiss.
		d.flow = std::min(d.flow, 2.0);
		d.heat = std::min(d.heat, 1.0);
		// Valves that stay open for so long make the dyno weak at low revs, but dull the sound.
		if (!spec.block.two_stroke && spec.block.rotors == 0) {
			d.overlap = std::min(d.overlap, 0.2);
			d.intake_later = std::min(d.intake_later, -15.0);
		}
	}
	// The realistic sounds have the wheels of a turbo in their pipes. The dyno does without: its numbers are fitted that way.
	const bool wheels = lucky && spec.turbo.boost_bar > 0 && spec.turbo.kind == Charger::Turbo;
	std::vector<double> kelvins; // Of every room so far.
	int mouths = 0, charged = -1;
	std::string out;
	std::istringstream lines(make_recipe(spec));
	std::string line;
	while (std::getline(lines, line)) {
		std::vector<std::string> words;
		std::istringstream split(line);
		for (std::string word; split >> word;)
			words.push_back(word);
		if (words.empty())
			continue;
		auto number = [&](size_t i) {
			double value = 0;
			std::from_chars(words[i].data(), words[i].data() + words[i].size(), value);
			return value;
		};
		auto scale = [&](size_t i, double by) { words[i] = text_of(number(i) * by); };
		if ((words[0] == "vol" || words[0] == "air" || words[0] == "case") && words.size() >= 3) {
			if (words[0] == "air" && number(1) > 1e5)
				charged = int(kelvins.size());
			kelvins.push_back(number(2));
		}
		mouths += words[0] == "out";
		if (words[0] == "valves" && words.size() >= 7) {
			const double both = number(4) - number(1), cut = std::max(both, 0.0) * (1 - d.overlap) / 2;
			words[1] = text_of(number(1) + cut);
			words[4] = text_of(number(4) - cut);
			words[2] = text_of(number(2) + d.intake_later);
			if (!spec.block.two_stroke) { // Its ports are as big as they really are.
				scale(5, d.flow);
				scale(6, d.flow);
			}
			if (lucky && !spec.block.two_stroke) {
				// Bigger valves than these don't fit in the head, and would empty the cylinder in one step.
				const double piston = 3.14159265 / 4 * spec.block.bore * spec.block.bore * 1e4;
				words[5] = text_of(std::min(number(5), 0.30 * piston));
				words[6] = text_of(std::min(number(6), 0.23 * piston));
			}
		} else if (words[0] == "cyl" && words.size() >= 3) {
			scale(2, d.heat);
		} else if (lucky && words[0] == "vol" && words.size() >= 2 && number(1) < 0.3) {
			// Joints are as wide as the pipes that meet there. Too tight for them, the gas sums run wild.
			scale(1, d.flow);
		} else if (words[0] == "pipe" && words.size() >= 3) {
			scale(2, d.flow);
		} else if (wheels && words[0] == "gap" && words.size() >= 5 && words[3] == words[4] && kelvins.at(size_t(number(1))) >= HOT && kelvins.at(size_t(number(2))) < HOT) {
			// The hot wheel. The game's is so wide that no bang notices it, and the dyno's even more. This much is what a
			// turbo of that size lets through: enough pressure in front of it for the work that it has to do.
			words[0] = "wheel";
			words[3] = text_of(0.6 * number(3));
			words[4] = text_of(0.6 * number(3));
		} else if (words[0] == "gap" && words.size() >= 5) {
			// A closed throttle stays as tight as it was. Other gaps are always as open.
			if (words[3] == words[4])
				scale(3, d.flow);
			scale(4, d.flow);
		} else if (!lucky && (words[0] == "luck" || words[0] == "pops")) {
			continue;
		}
		for (size_t i = 0; i < words.size(); i++)
			out += (i ? " " : "") + words[i];
		out += '\n';
	}
	if (wheels && charged >= 0) {
		// The cold wheel breathes through a filter and a snorkel.
		const double litres = spec.litres(), grams = litres * spec.redline_rpm / 120 * 1.1 * (1 + spec.turbo.boost_bar), snorkel = std::clamp(0.17 * grams, 6.0, 200.0);
		out += "vol " + text_of(3 * litres) + " 300 5\n";
		out += "pipe 0.45 " + text_of(snorkel) + " 300 0.012 0 v" + std::to_string(kelvins.size()) + " o" + std::to_string(mouths) + "\n";
		out += "out " + text_of(spec.intake.gain) + "\n";
		out += "blower " + std::to_string(kelvins.size()) + " " + std::to_string(charged) + " " + text_of(2.5 * litres) + " " + text_of(grams) + "\n";
	}
	return lucky ? out : out + "luck 0 0 0\npops 0 -1\n";
}

std::string make_dyno_recipe(const EngineSpec &spec) {
	return corrected(spec, false);
}

std::string make_real_recipe(const EngineSpec &spec) {
	return corrected(spec, true) + (spec.block.rotors > 0 || (spec.block.two_stroke && spec.block.crankcase > 0) ? "" : "snap 3\n") + "coast 0.7\n";
}

// --- Checks ------------------------------------------------------------------------------------

static bool rotors_wrong(const EngineSpec &e) {
	const BlockSpec &b = e.block;
	if (b.rotors == 0)
		return false;
	if (b.rotors < 0 || e.cylinders() != 3 * b.rotors)
		return true;
	// A recipe that somebody else wrote doesn't say what the rotors look like.
	const double swept = 3.14159265 / 4 * b.bore * b.bore * b.stroke;
	return e.raw_recipe.empty() && !(std::fabs(rotor_sweep(b) / swept - 1) < 0.02);
}

bool validate(const EngineSpec &e, std::string &why) {
	auto wrong = [&](const std::string &what) {
		why = what;
		return false;
	};
	const auto positive = [](std::initializer_list<double> all) {
		return std::all_of(all.begin(), all.end(), [](double each) { return std::isfinite(each) && each > 0; });
	};
	const int count = e.cylinders();
	if (count < 1 || count > MOST_CYLINDERS)
		return wrong("an engine has 1 to 16 cylinders");
	std::vector<int> order = e.block.fires;
	std::sort(order.begin(), order.end());
	for (int i = 0; i < count; i++)
		if (order[i] != i)
			return wrong("block.fires must name every cylinder once, from 0");
	if (!e.block.gaps.empty()) {
		double turn = 0;
		for (double gap : e.block.gaps) {
			if (!std::isfinite(gap) || gap < 0)
				return wrong("block.gaps must not be negative");
			turn += gap;
		}
		if (e.block.gaps.size() != e.block.fires.size() || std::fabs(turn - e.cycle()) > 0.01)
			return wrong("block.gaps needs one gap for each cylinder, 720 degrees together or 360 in a two stroke");
	}
	if (!positive({ e.block.bore, e.block.stroke }) || !(e.block.compression > 1) || !(e.block.rod_ratio > 0.5))
		return wrong("block needs a bore, a stroke, a compression above 1 and a rod_ratio above 0.5");
	if (e.block.two_stroke) {
		if (e.block.rotors > 0)
			return wrong("a rotary is no two stroke");
		if (e.block.crankcase != 0 && !(e.block.crankcase >= 1.1 && e.block.crankcase <= 2))
			return wrong("block.crankcase is 1.1 to 2, or 0 with a blower");
		if (!(e.valves.intake_closes <= 360) || !(e.valves.exhaust_closes <= 360))
			return wrong("the ports of a two stroke open and close between 0 and 360 degrees");
	}
	if (rotors_wrong(e))
		return wrong("a rotary has three cylinders for each rotor, and a bore and stroke that sweep as much as one side of it");
	if (!positive({ e.valves.intake_cm2, e.valves.exhaust_cm2 }) || !(e.valves.intake_closes > e.valves.intake_opens) || !(e.valves.exhaust_closes > e.valves.exhaust_opens))
		return wrong("valves must open before they close, and by more than nothing");
	if (!positive({ e.idle_rpm }) || !(e.redline_rpm > e.idle_rpm))
		return wrong("redline_rpm must be above idle_rpm");
	if (!(e.turbo.boost_bar >= 0) || !(e.turbo.full_rpm > e.turbo.from_rpm))
		return wrong("turbo.full_rpm must be above turbo.from_rpm, and boost_bar not negative");
	if (e.turbo.shafts < 1 || e.turbo.shafts > 2 || !(e.turbo.size >= 0.3 && e.turbo.size <= 3))
		return wrong("turbo.shafts is 1 or 2, and turbo.size 0.3 to 3");
	const DriveSpec &d = e.drive;
	if (!positive({ d.idle_rpm, d.inertia, d.stall_rpm, d.converter_stall_rpm, d.peak_torque_nm, d.valve_flow, d.cam_peak_rpm, d.wheel_radius_m, d.reverse_ratio, d.clutch_nm }) || !(d.max_rpm > d.idle_rpm))
		return wrong("drive has a number that must be above zero, or max_rpm is below idle_rpm");
	if (d.ratios.empty() || std::any_of(d.ratios.begin(), d.ratios.end(), [](double each) { return !(each > 0); }))
		return wrong("drive.ratios needs at least one gear, all above zero");
	if (!(d.calm_up_rpm >= 0 && d.calm_down_rpm >= 0) || (d.calm_up_rpm > 0 && !(d.calm_up_rpm > d.calm_down_rpm)))
		return wrong("drive.calm_up_rpm must be above calm_down_rpm, or both 0");
	if (!(d.kick_down_rpm >= 0) || (d.kick_down_rpm > 0 && !(d.kick_down_rpm < d.shift_up_rpm)))
		return wrong("drive.kick_down_rpm must be below shift_up_rpm, or 0");
	if (e.turbo.boost_bar > 0 && !positive({ d.shaft_inertia, d.shaft_rpm, d.boost_full_rpm }))
		return wrong("a turbo needs drive.shaft_inertia, shaft_rpm and boost_full_rpm");
	if (!positive({ e.dyno.flow, e.dyno.heat }) || e.dyno.flow > 10 || e.dyno.heat > 3 || !(e.dyno.overlap >= 0 && e.dyno.overlap <= 1) || !(std::fabs(e.dyno.intake_later) <= 90) || !(e.dyno.octane >= 1 && e.dyno.octane <= 100) || !(e.dyno.choke_mach >= 0.1 && e.dyno.choke_mach <= 10) || !(e.dyno.boost_full_rpm >= 0 && e.dyno.boost_full_rpm <= 30000))
		return wrong("dyno needs a flow up to 10, a heat up to 3, an overlap of 0 to 1 an intake_later within 90 degrees, an octane of 1 to 100, a choke_mach of 0.1 to 10, and a boost_full_rpm up to 30000");
	if (!e.raw_recipe.empty())
		return true;

	const IntakeSpec &in = e.intake;
	if (!positive({ in.throttle_cm2, in.closed_cm2_per_litre, in.runner_m, in.runner_cm2, in.plenum_litres }))
		return wrong("intake sizes must be above zero");
	if (in.kind != IntakeKind::Turbo && !positive({ in.box_litres, in.mouth_m, in.mouth_cm2 }))
		return wrong("an open intake needs box_litres, mouth_m and mouth_cm2");
	if (in.kind != IntakeKind::Turbo && e.turbo.boost_bar > 0)
		return wrong("turbo.boost_bar needs the intake kind turbo");
	std::set<std::string> volumes;
	std::vector<int> joined(count, 0);
	int ends = 0;
	for (size_t i = 0; i < e.exhaust.size(); i++) {
		const ExhaustPart &p = e.exhaust[i];
		const std::string where = "exhaust part " + std::to_string(i) + ": ";
		const bool starts = p.kind == ExhaustPart::Pipe || p.kind == ExhaustPart::Gap || p.kind == ExhaustPart::Tail || p.kind == ExhaustPart::Open;
		const bool stops = p.kind == ExhaustPart::Pipe || p.kind == ExhaustPart::Gap || p.kind == ExhaustPart::Primary;
		const bool chamber = p.kind == ExhaustPart::Chamber;
		if (starts && !volumes.count(p.from))
			return wrong(where + "no volume called '" + p.from + "' before it");
		if (stops && !volumes.count(p.to))
			return wrong(where + "no volume called '" + p.to + "' before it");
		if (p.kind == ExhaustPart::Volume) {
			if (p.id.empty() || !volumes.insert(p.id).second)
				return wrong(where + "a volume needs an id of its own");
			if (!positive({ p.litres, p.kelvin }))
				return wrong(where + "litres and kelvin must be above zero");
		} else if (!positive({ p.cm2 }) || (p.kind != ExhaustPart::Gap && !positive({ p.metres, p.kelvin }))) {
			return wrong(where + "sizes must be above zero");
		}
		if (chamber && (!e.block.two_stroke || !positive({ p.belly, p.end_cm2, p.after_m, p.box_m })))
			return wrong(where + "a chamber needs a two stroke, and a belly, end_cm2, after_m and box_m");
		if (p.kind == ExhaustPart::Primary || chamber) {
			if (p.cylinder < 0 || p.cylinder >= count)
				return wrong(where + "there is no such cylinder");
			joined[p.cylinder]++;
		}
		if (p.kind == ExhaustPart::Tail && (!positive({ p.box_m, p.after_m }) || (p.second_m > 0 && !positive({ p.second_litres }))))
			return wrong(where + "a tail needs box_m and after_m, and a second silencer its litres");
		ends += chamber || p.kind == ExhaustPart::Tail || p.kind == ExhaustPart::Open;
	}
	if (std::any_of(joined.begin(), joined.end(), [](int pipes) { return pipes != 1; }))
		return wrong("every cylinder needs one primary pipe");
	if (ends == 0)
		return wrong("the exhaust needs a tail or an open end");
	return true;
}

bool spec_from_recipe(const std::string &recipe, EngineSpec &to, std::string &why) {
	EngineSpec e;
	e.name = "recipe";
	e.raw_recipe = recipe;
	e.block.strength.clear();
	e.intake.kind = IntakeKind::Airbox;
	std::vector<double> at;
	double turns = 1;
	std::istringstream lines(recipe);
	std::string line;
	while (std::getline(lines, line)) {
		// The first word, and then numbers. The names of pipe ends count as 0.
		std::vector<std::string_view> words;
		for (size_t from = line.find_first_not_of(" \t\r"); from < line.size();) {
			const size_t end = std::min(line.find_first_of(" \t\r", from), line.size());
			words.push_back(std::string_view(line).substr(from, end - from));
			from = line.find_first_not_of(" \t\r", end);
		}
		if (words.empty())
			continue;
		auto n = [&](size_t i, double otherwise) {
			double number = otherwise;
			if (i < words.size())
				std::from_chars(words[i].data(), words[i].data() + words[i].size(), number);
			return number;
		};
		const std::string_view word = words[0];
		if (word == "engine") {
			e.block.bore = n(1, 0), e.block.stroke = n(2, 0), e.block.rod_ratio = n(3, 1.6), e.block.compression = n(4, 9);
			e.block.diesel = n(5, 0) == 1;
		} else if (word == "valves") {
			e.valves = { n(1, 342), n(2, 588), n(3, 128), n(4, 380), n(5, 8), n(6, 6.5) };
		} else if (word == "turns") {
			turns = n(1, 1);
		} else if (word == "strokes") {
			e.block.two_stroke = n(1, 4) == 2;
			e.block.crankcase = 0;
		} else if (word == "case") {
			e.block.crankcase = 1.4;
		} else if (word == "revs") {
			e.idle_rpm = n(1, 900), e.redline_rpm = n(2, 7000), e.turbo.from_rpm = n(3, 2200), e.turbo.full_rpm = n(4, 3600);
		} else if (word == "sound") {
			e.voice.top = n(5, 1), e.voice.trim = n(6, 1);
		} else if (word == "pops") {
			e.voice.pops = n(1, 0);
		} else if (word == "cyl") {
			at.push_back(n(1, 0));
			e.block.strength.push_back(n(2, 1));
		} else if (word == "air" && n(1, 1e5) > 1e5) {
			e.intake.kind = IntakeKind::Turbo;
			e.turbo.boost_bar = n(1, 1e5) / 1e5 - 1;
		}
	}
	if (turns < 1)
		e.block.rotors = int(at.size() / 3);
	e.block.fires.resize(at.size());
	for (size_t i = 0; i < at.size(); i++)
		e.block.fires[i] = int(i);
	std::stable_sort(e.block.fires.begin(), e.block.fires.end(), [&](int a, int b) { return at[a] < at[b]; });
	for (size_t i = 0; i < at.size(); i++)
		e.block.gaps.push_back(i + 1 < at.size() ? at[e.block.fires[i + 1]] - at[e.block.fires[i]] : e.cycle() - at[e.block.fires[i]] + at[e.block.fires[0]]);
	DriveSpec &d = e.drive;
	d.idle_rpm = e.idle_rpm;
	d.max_rpm = e.redline_rpm;
	d.boost_full_rpm = e.turbo.full_rpm;
	d.stall_rpm = 0.44 * e.idle_rpm;
	d.inertia = 0.095 * std::max(e.litres(), 0.1);
	d.shift_up_rpm = 0.908 * d.max_rpm;
	d.shift_down_rpm = 0.71 * d.max_rpm;
	if (!validate(e, why))
		return false;
	live::Engine test;
	if (!test.load(recipe, 48000)) {
		why = "the live engine can't read this recipe";
		return false;
	}
	to = e;
	return true;
}

// --- Loudness ----------------------------------------------------------------------------------

namespace {

// Loudness at steady revs and full gas: before it was evened out, and of what comes out.
struct Heard { double engine = 0, out = 0; };

Heard hear(const std::string &recipe, double rpm, bool quick) {
	const int RATE = quick ? 24000 : 48000;
	live::Engine engine;
	Heard heard;
	if (!engine.load(recipe, RATE))
		return heard;
	live::Controls wanted;
	wanted.rpm = float(rpm);
	wanted.gas = 1;
	std::vector<float> sound(size_t(RATE * (quick ? 9 : 16) / 10));
	engine.play(wanted, sound.data(), int(sound.size()));
	if (engine.broken)
		return heard;
	const double keep = 1 / (1 + 2 * 3.14159265358979 * 350 / RATE);
	double high = 0, last = 0, power = 0;
	for (size_t i = size_t(RATE / 2); i < sound.size(); i++) {
		high = keep * (high + sound[i] - last);
		last = sound[i];
		power += high * high;
	}
	heard.engine = engine.loudest;
	heard.out = std::sqrt(power / (sound.size() - size_t(RATE / 2)));
	return heard;
}

} // namespace

bool calibrate(EngineSpec &spec, bool quick) {
	if (!spec.raw_recipe.empty())
		return true; // Its loudness is part of the text.
	// recipes.py makes the live engine as loud as Gunkride's recorded loops, and the presets have what
	// that gave. A new engine has no loops, so this makes it about as loud as those. The leveller in the live engine gives 0.17 at
	// its loudest and less at lower revs. A higher goal than this would drive it into its soft clipper.
	constexpr double GOAL = 0.10;
	const int STEPS = quick ? 3 : 7;
	EngineSpec test = spec;
	test.voice.pops = 0;
	test.voice.top = test.voice.trim = 1;
	auto listen = [&] {
		const std::string recipe = make_recipe(test);
		std::vector<Heard> heard(size_t(STEPS), Heard{});
		parallel_for(STEPS, [&](int i) {
			heard[size_t(i)] = hear(recipe, spec.idle_rpm * std::pow(spec.redline_rpm / spec.idle_rpm, quick ? 0.35 + 0.3 * i : i / (STEPS - 1.0)), quick);
		});
		return heard;
	};
	double top = 0;
	for (const Heard &each : listen()) {
		if (!(each.engine > 0))
			return false;
		top = std::max(top, each.engine);
	}
	test.voice.top = top;
	const std::vector<Heard> heard = listen();
	double sum = 0;
	int count = 0;
	for (int i = quick ? 0 : 1; i < STEPS; i += quick ? 1 : 2, count++) {
		if (!(heard[i].out > 0))
			return false;
		sum += std::log(GOAL / heard[i].out);
	}
	// So short and dull a listen misses about this much.
	const double missed = quick ? 1.35 : 1;
	spec.voice.top = top * missed;
	spec.voice.trim = std::exp(sum / count) * missed;
	return true;
}

// --- JSON --------------------------------------------------------------------------------------

using json = nlohmann::json;

NLOHMANN_JSON_SERIALIZE_ENUM(Charger, { { Charger::Turbo, "turbo" }, { Charger::Roots, "roots" }, { Charger::Screw, "screw" }, { Charger::Centrifugal, "centrifugal" } })
NLOHMANN_JSON_SERIALIZE_ENUM(Vent, { { Vent::Usual, "usual" }, { Vent::Open, "open" }, { Vent::Recirculating, "recirculating" }, { Vent::None, "none" } })
NLOHMANN_JSON_SERIALIZE_ENUM(IntakeKind, { { IntakeKind::Turbo, "turbo" }, { IntakeKind::Airbox, "airbox" }, { IntakeKind::Trumpets, "trumpets" } })
NLOHMANN_JSON_SERIALIZE_ENUM(ExhaustPart::Kind, { { ExhaustPart::Volume, "volume" }, { ExhaustPart::Primary, "primary" }, { ExhaustPart::Pipe, "pipe" }, { ExhaustPart::Gap, "gap" }, { ExhaustPart::Tail, "tail" }, { ExhaustPart::Open, "open" }, { ExhaustPart::Chamber, "chamber" } })

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(BlockSpec, fires, gaps, strength, bore, stroke, rod_ratio, compression, diesel, two_stroke, crankcase, vee, stagger, star, rotors, rotor_radius, eccentricity, rotor_width)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(ValveSpec, intake_opens, intake_closes, exhaust_opens, exhaust_closes, intake_cm2, exhaust_cm2)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(IntakeSpec, kind, throttle_cm2, closed_cm2_per_litre, runner_m, runner_cm2, plenum_litres, box_litres, mouth_m, mouth_cm2, gain)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(TurboSpec, boost_bar, from_rpm, full_rpm, kind, shafts, size, vent)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(VoiceSpec, rough, rough_off, missed_off, hiss_valves, hiss_tail, metal, walls, valve_noise, rattle, rasp, bite, rush, pops, top, trim, real_top)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(DynoSpec, flow, heat, overlap, intake_later, octane, boost_full_rpm, choke_mach)
NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(DriveSpec, idle_rpm, max_rpm, peak_torque_nm, engine_braking_nm, valve_flow, cam_peak_rpm, cam_overlap, inertia, stall_rpm, converter_stall_rpm, boost_full_rpm, boost_share, shaft_inertia, shaft_rpm, taper, turbo_chatters, antilag, hard_limiter, lies_along, pop_chance, cooling, clutch_nm, ratios, reverse_ratio, wheel_radius_m, shift_up_rpm, shift_down_rpm, shift_time_s, calm_up_rpm, calm_down_rpm, kick_down_rpm, straight_gears)

// Only what this kind of part uses, or the files would be full of zeros.
static void to_json(json &j, const ExhaustPart &p) {
	const ExhaustPart usual;
	j = json{ { "kind", p.kind } };
	auto put = [&](const char *key, const auto &value, const auto &plain) {
		if (value != plain)
			j[key] = value;
	};
	put("id", p.id, usual.id);
	if (p.kind == ExhaustPart::Primary || p.kind == ExhaustPart::Chamber)
		j["cylinder"] = p.cylinder;
	put("from", p.from, usual.from);
	put("to", p.to, usual.to);
	put("metres", p.metres, usual.metres);
	put("cm2", p.cm2, usual.cm2);
	put("litres", p.litres, usual.litres);
	put("kelvin", p.kelvin, usual.kelvin);
	put("walls", p.walls, usual.walls);
	put("rub", p.rub, usual.rub);
	put("soak", p.soak, usual.soak);
	put("gain", p.gain, usual.gain);
	put("belly", p.belly, usual.belly);
	put("end_cm2", p.end_cm2, usual.end_cm2);
	put("box_m", p.box_m, usual.box_m);
	put("after_m", p.after_m, usual.after_m);
	put("wool", p.wool, usual.wool);
	put("chamber_litres", p.chamber_litres, usual.chamber_litres);
	put("second_m", p.second_m, usual.second_m);
	put("second_litres", p.second_litres, usual.second_litres);
}

static void from_json(const json &j, ExhaustPart &p) {
	const ExhaustPart usual;
	j.at("kind").get_to(p.kind);
	p.id = j.value("id", usual.id);
	p.from = j.value("from", usual.from);
	p.to = j.value("to", usual.to);
	p.cylinder = j.value("cylinder", usual.cylinder);
	p.metres = j.value("metres", usual.metres);
	p.cm2 = j.value("cm2", usual.cm2);
	p.litres = j.value("litres", usual.litres);
	p.kelvin = j.value("kelvin", usual.kelvin);
	p.walls = j.value("walls", usual.walls);
	p.rub = j.value("rub", usual.rub);
	p.soak = j.value("soak", usual.soak);
	p.gain = j.value("gain", usual.gain);
	p.belly = j.value("belly", usual.belly);
	p.end_cm2 = j.value("end_cm2", usual.end_cm2);
	p.box_m = j.value("box_m", usual.box_m);
	p.after_m = j.value("after_m", usual.after_m);
	p.wool = j.value("wool", usual.wool);
	p.chamber_litres = j.value("chamber_litres", usual.chamber_litres);
	p.second_m = j.value("second_m", usual.second_m);
	p.second_litres = j.value("second_litres", usual.second_litres);
}

NLOHMANN_DEFINE_TYPE_NON_INTRUSIVE_WITH_DEFAULT(EngineSpec, name, about, block, valves, intake, turbo, exhaust, idle_rpm, redline_rpm, voice, dyno, drive, raw_recipe)

std::string to_json(const EngineSpec &spec) {
	json j = spec;
	if (spec.raw_recipe.empty())
		j.erase("raw_recipe");
	// Names come from people, and a broken letter in one is no reason to throw.
	return j.dump(2, ' ', false, json::error_handler_t::replace) + "\n";
}

bool from_json(const std::string &text, EngineSpec &to, std::string &why) {
	EngineSpec spec;
	try {
		json::parse(text).get_to(spec);
	} catch (const json::exception &error) {
		why = error.what();
		return false;
	}
	if (!validate(spec, why))
		return false;
	to = std::move(spec);
	return true;
}

} // namespace ngen
