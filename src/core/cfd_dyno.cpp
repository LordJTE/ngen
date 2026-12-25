#include "cfd_dyno.hpp"

#include <algorithm>
#include <array>
#include <cmath>

#include "drivetrain.hpp"
#include "even_line.hpp"
#include "live_core.h"
#include "parallel.hpp"

namespace ngen {

static constexpr double PI = 3.14159265358979323846;
static constexpr double AIR_CONSTANT = 287.0;

CfdPoint CfdCurve::at(double rpm) const {
	if (points.empty())
		return {};
	if (rpm <= points.front().rpm)
		return points.front();
	if (rpm >= points.back().rpm)
		return points.back();
	const auto after = std::upper_bound(points.begin(), points.end(), rpm, [](double r, const CfdPoint &p) { return r < p.rpm; });
	const size_t before = size_t(after - points.begin()) - 1;
	auto mix = [&](double CfdPoint::*what) {
		return even_line([&](size_t i) { return points[i].rpm; }, [&](size_t i) { return points[i].*what; }, points.size(), before, rpm);
	};
	return { rpm, mix(&CfdPoint::open_nm), mix(&CfdPoint::boosted_nm), mix(&CfdPoint::closed_nm), mix(&CfdPoint::friction_nm),
		mix(&CfdPoint::filling), mix(&CfdPoint::boosted_filling), mix(&CfdPoint::peak_bar) };
}

double CfdCurve::peak_nm() const {
	double most = 0;
	for (const CfdPoint &p : points)
		most = std::max(most, p.boosted_nm - p.friction_nm);
	return most;
}

namespace {

struct Measured {
	bool ok = false;
	double nm = 0, air_kg = 0; // Per cycle, of all cylinders.
	double peak_pa = 0;
};

// Turns is spec.turns(): a rotary needs more of its shaft's turns for a cycle.
Measured measure(const std::string &recipe, double rpm, double turns, bool open, double boost_bar, const SweepOptions &options, int RATE = 48000) {
	Measured out;
	live::Engine engine;
	if (!engine.load(recipe, RATE))
		return out;
	live::Controls wanted;
	wanted.rpm = float(rpm);
	wanted.gas = open ? 1.0f : 0.0f;
	wanted.spark = open;
	wanted.has_sim = true;
	wanted.boost_bar = float(boost_bar);
	const auto cancelled = [&] { return options.cancel && *options.cancel; };
	float sound[256];
	// Slow engines need more than a few bangs until they are steady.
	const double settle = std::max(options.settle_s, 6 * 120 / (rpm * turns));
	for (int left = int(settle * RATE); left > 0; left -= 256) {
		if (cancelled())
			return out;
		engine.play(wanted, sound, std::min(left, 256));
	}
	const double start = engine.probe().angle_deg, end = start + 720.0 * options.cycles;
	double before = start, work = 0, air = 0;
	// The crank speeds up and slows down with the bangs, so the work goes by angle and not by time.
	const int most = int(2.0 * options.cycles * 120 / (rpm * turns) * RATE);
	for (int i = 0; i < most && before < end; i++) {
		if ((i & 255) == 0 && cancelled())
			return out;
		engine.play(wanted, sound, 1);
		const live::Probe now = engine.probe();
		work += now.torque_nm * (now.angle_deg - before);
		air += now.intake_kg_s / RATE;
		out.peak_pa = std::max(out.peak_pa, double(now.peak_pa));
		before = now.angle_deg;
	}
	if (engine.broken || before < end)
		return out;
	out.nm = work / (before - start);
	out.air_kg = air / options.cycles;
	out.ok = std::isfinite(out.nm) && std::isfinite(out.air_kg);
	return out;
}

// Chen and Flynn's sum for the friction of an engine: some is always there, some comes from the
// pressure on the rings and bearings, and the rest from the speed of the pistons.
double friction_nm(const EngineSpec &spec, double rpm, double peak_bar) {
	const double speed = 2 * spec.block.stroke * rpm * spec.turns() / 60;
	const double bar = 0.4 + 0.005 * peak_bar + 0.09 * speed + 0.0009 * speed * speed;
	return bar * 1e5 * (spec.block.two_stroke ? 0.8 * spec.sold_litres() : spec.litres()) * 1e-3 / (4 * PI);
}

} // namespace

double squeeze(const EngineSpec &spec, double boost_bar) {
	return spec.block.compression * std::sqrt(1 + std::max(boost_bar, 0.0));
}

double knock_share(const EngineSpec &spec, double rpm, double boost_bar) {
	if (spec.block.diesel)
		return 1;
	const double over = squeeze(spec, boost_bar) - spec.dyno.octane;
	// Slow engines knock sooner, because the mixture has more time to go off by itself.
	const double slow = std::clamp(1.25 - 0.5 * rpm / std::max(spec.redline_rpm, 1.0), 0.75, 1.25);
	return over > 0 ? std::exp(-0.05 * over * slow) : 1;
}

double ram_share(const EngineSpec &spec, double rpm) {
	if (spec.block.two_stroke) // Nothing swings in after its ports close, and its exhaust is in the sums.
		return 0;
	const BlockSpec &b = spec.block;
	constexpr double SOUND = 345, DENSITY = 1.18, PORT = 0.09; // The port in the head belongs to the pipe.
	const double piston = PI / 4 * b.bore * b.bore, area = spec.intake.runner_cm2 * 1e-4, length = spec.intake.runner_m + PORT;
	// How late the intake closes, where 60 degrees after the bottom is usual.
	const double late = std::clamp((spec.valves.intake_closes - 540) / 60, 0.0, 2.0);
	// The push of the air itself grows with the square of its speed, until the pipe is too narrow.
	const double speed = std::min(PI * b.stroke * rpm * spec.turns() / 60 * piston / area, 0.6 * SOUND);
	const double push = 0.5 * DENSITY * speed * speed / 1e5;
	// Engelman's sum for the speed at which the pipe and the cylinder swing together.
	const double around = piston * b.stroke * (b.compression + 1) / (2 * (b.compression - 1));
	const double tuned = 60 / 2.1 * SOUND / (2 * PI) * std::sqrt(area / (length * around));
	const double off = std::log(rpm * spec.turns() / tuned) / 0.35;
	// What is pushed in needs an open valve, and below that speed it only leaves again.
	return late * (0.9 * push + 0.09 * std::exp(-off * off));
}

double breath_share(const EngineSpec &spec, double rpm) {
	const BlockSpec &b = spec.block;
	if (b.two_stroke) // What its ports let through is in the sums.
		return 1;
	constexpr double SOUND = 345, USUAL_DEG = 246;
	const double piston = PI / 4 * b.bore * b.bore, speed = 2 * b.stroke * rpm * spec.turns() / 60;
	// Taylor's Mach number of the intake valves: how fast the air has to go through them on average.
	// Longer cams give it more time.
	const double open = spec.valves.intake_cm2 * 1e-4 * (spec.valves.intake_closes - spec.valves.intake_opens) / USUAL_DEG;
	const double choked = 1 / (1 + std::pow(piston * speed / (open * SOUND) / spec.dyno.choke_mach, 6));
	// Slow air has time to get warm on its way in, and the mixture burns lazily without a swirl. The
	// long seals of a rotor leak instead, and the slower it turns, the more time they have.
	const double lazy = b.rotors > 0 ? 0.35 * std::exp(-rpm / 2000) : 0.2 * std::exp(-speed / 3);
	return choked * (1 - lazy);
}

CfdCurve run_cfd_sweep(const EngineSpec &spec, const SweepOptions &options) {
	CfdCurve curve;
	curve.boost_bar = spec.turbo.boost_bar;
	const bool turbo = curve.boost_bar > 0;
	const std::string recipe = make_dyno_recipe(spec);
	EngineSpec less = spec;
	less.dyno.flow = std::max(1.0, spec.dyno.flow * 0.6);
	const std::string narrow = make_dyno_recipe(less);
	const double slowest = 0.8 * spec.idle_rpm, fastest = spec.redline_rpm;
	const int steps = std::max(options.steps, 2);
	const int kinds = turbo ? 3 : 2; // Closed, open and boosted.
	std::vector<Measured> measured(size_t(steps) * kinds);
	auto rpm_of = [&](int step) { return slowest + (fastest - slowest) * step / (steps - 1.0); };
	parallel_for(steps * kinds, [&](int i) {
		const int kind = i % kinds;
		if ((options.only >= 0 && i / kinds != options.only) || (kind == 0 && !options.closed)) {
			measured[i].ok = true;
			return;
		}
		// Very short pipes at very high revs can go wrong. Finer steps get most of those right.
		// The last try has narrower pipes: a bit too little air is better than no answer.
		for (int rate : { 48000, 96000, 0 })
			if (!measured[i].ok)
				measured[i] = measure(rate ? recipe : narrow, rpm_of(i / kinds), spec.turns(), kind > 0, kind == 2 ? curve.boost_bar : 0, options, rate ? rate : 96000);
	});
	const bool all = std::all_of(measured.begin(), measured.end(), [](const Measured &m) { return m.ok; });
	if (!all || (options.cancel && *options.cancel))
		return curve;
	// Kilograms that would fill it at 1 bar: the turbo's air is at 320 K in the recipe, and other
	// engines breathe the 300 K outside.
	const double full = 1e5 * spec.litres() / spec.turns() * 1e-3 / (AIR_CONSTANT * (spec.intake.kind == IntakeKind::Turbo ? 320 : 300));
	for (int step = 0; step < steps; step++) {
		if (options.only >= 0 && step != options.only)
			continue;
		const Measured &closed = measured[step * kinds], &open = measured[step * kinds + 1], &boosted = measured[step * kinds + kinds - 1];
		CfdPoint p;
		p.rpm = rpm_of(step);
		p.closed_nm = closed.nm;
		const double ram = (1 + ram_share(spec, p.rpm)) * breath_share(spec, p.rpm);
		p.open_nm = open.nm * ram * knock_share(spec, p.rpm, 0);
		p.boosted_nm = boosted.nm * ram * knock_share(spec, p.rpm, curve.boost_bar);
		p.peak_bar = boosted.peak_pa / 1e5;
		p.friction_nm = friction_nm(spec, p.rpm, p.peak_bar);
		p.filling = open.air_kg / full * ram;
		p.boosted_filling = boosted.air_kg / (full * (1 + curve.boost_bar)) * ram;
		curve.points.push_back(p);
	}
	return curve;
}

// How far off a curve is, squared.
static double misses(const EngineSpec &spec, const CfdCurve &curve, const DynoTarget &target) {
	CarEngine engine(spec);
	engine.set_curve(curve);
	if (!engine.uses_cfd())
		return 1e3;
	const std::vector<DynoPoint> points = DynoBench(engine).constant_rpm();
	auto nm_at = [&](double rpm) {
		for (size_t i = 1; i < points.size(); i++)
			if (points[i].rpm >= rpm)
				return points[i - 1].torque_nm + (points[i].torque_nm - points[i - 1].torque_nm) * (rpm - points[i - 1].rpm) / (points[i].rpm - points[i - 1].rpm);
		return points.back().torque_nm;
	};
	const double power_nm = target.power_kw * 1000 / (target.power_rpm * RPM_TO_RAD);
	double sum = std::pow(nm_at(target.torque_rpm) / target.torque_nm - 1, 2) + std::pow(nm_at(target.power_rpm) / power_nm - 1, 2);
	// Nowhere else should it have more torque or more power than the most that the real one has.
	double over = 0;
	for (const DynoPoint &p : points)
		over += std::pow(std::max({ p.torque_nm / target.torque_nm - 1, p.power_kw / target.power_kw - 1, 0.0 }), 2);
	// Where a maker gives the most power, there it is over: a bit further it has less. And without a turbo
	// it takes some revs to get to the most torque.
	const double past = std::min(1.12 * target.power_rpm, points.back().rpm);
	const double too_strong = nm_at(past) * past / (power_nm * target.power_rpm) - (1 - 0.25 * (past / target.power_rpm - 1));
	const double too_soon = spec.turbo.boost_bar > 0 ? 0 : nm_at(target.torque_rpm / 2) / target.torque_nm - 0.88;
	return sum + over / double(points.size()) * 4 + std::pow(std::max(too_strong, 0.0), 2) + std::pow(std::max(too_soon, 0.0), 2);
}

// The same for an engine that wasn't measured yet. Where its valves choke needs no gas sums, so this
// tries them all and keeps the best.
static double misses(EngineSpec &spec, const DynoTarget &target) {
	SweepOptions options;
	options.steps = 9;
	options.cycles = 3;
	options.settle_s = 0.35;
	options.closed = false;
	const CfdCurve measured = run_cfd_sweep(spec, options);
	if (!measured.ok())
		return 1e3;
	const EngineSpec before = spec;
	double least = 1e3, best = before.dyno.choke_mach;
	for (double mach = 0.14; mach < 0.905; mach += 0.02) {
		spec.dyno.choke_mach = mach;
		CfdCurve curve = measured;
		for (CfdPoint &p : curve.points) {
			const double change = breath_share(spec, p.rpm) / breath_share(before, p.rpm);
			for (double *each : { &p.open_nm, &p.boosted_nm, &p.filling, &p.boosted_filling })
				*each *= change;
		}
		const double cost = misses(spec, curve, target);
		if (cost < least) {
			least = cost;
			best = mach;
		}
	}
	spec.dyno.choke_mach = best;
	return least;
}

// Nelder and Mead's search: a shape with one corner more than there are numbers crawls downhill.
double fit_dyno(EngineSpec &spec, const DynoTarget &target) {
	using Place = std::array<double, 4>;
	if (!(target.torque_nm > 0 && target.torque_rpm > 0 && target.power_kw > 0 && target.power_rpm > 0))
		return -1;
	// Each number is about as big a step as the others here, and never leaves what makes sense. Wider
	// pipes would go wrong as soon as somebody changes a part, and a later intake leaves no room for cams.
	auto apply = [&](const Place &x) {
		EngineSpec test = spec;
		test.dyno.flow = std::clamp(std::exp(x[0]), 1.0, 3.6);
		test.dyno.heat = std::clamp(std::exp(x[1]), 0.4, 3.0);
		test.dyno.overlap = std::clamp(x[2], 0.0, 1.0);
		test.dyno.intake_later = std::clamp(x[3] * 50, -30.0, 5.0);
		return test;
	};
	auto cost = [&](const Place &x) {
		EngineSpec test = apply(x);
		return misses(test, target);
	};
	// It can't have its most torque before the turbo is there, whatever it breathes like. The last bit of the
	// pressure comes slowly, so it has to be nearly there a bit sooner.
	if (spec.turbo.boost_bar > 0 && spec.drive.boost_full_rpm > target.torque_rpm)
		spec.dyno.boost_full_rpm = std::round(target.torque_rpm * 0.9);
	const DynoSpec usual;
	std::array<Place, 5> places;
	std::array<double, 5> costs;
	// It would get stuck in the nearest dip, so it first looks around for the best one to start in.
	Place first{ std::log(usual.flow), std::log(usual.heat), usual.overlap, usual.intake_later / 50 };
	double first_cost = cost(first);
	for (int i = 0; i < 16; i++) {
		const Place other{ std::log(i & 1 ? 3.0 : 1.7), std::log(i & 2 ? 1.5 : 0.9), i & 4 ? 0.5 : 0.1, i & 8 ? 0.1 : -0.3 };
		const double other_cost = cost(other);
		if (other_cost < first_cost) {
			first = other;
			first_cost = other_cost;
		}
	}
	places.fill(first);
	const double steps[4] = { 0.4, 0.2, -0.25, 0.5 };
	for (int i = 0; i < 4; i++)
		places[i + 1][i] += steps[i];
	for (int i = 0; i < 5; i++)
		costs[i] = cost(places[i]);
	for (int round = 0; round < 60; round++) {
		std::array<int, 5> order{ 0, 1, 2, 3, 4 };
		std::sort(order.begin(), order.end(), [&](int a, int b) { return costs[a] < costs[b]; });
		const int best = order[0], worst = order[4];
		if (costs[best] < 1e-5 || costs[worst] - costs[best] < 2e-5)
			break;
		Place middle{};
		for (int i = 0; i < 4; i++)
			for (int k = 0; k < 4; k++)
				middle[k] += places[order[i]][k] / 4;
		auto along = [&](double far) {
			Place p;
			for (int k = 0; k < 4; k++)
				p[k] = middle[k] + far * (places[worst][k] - middle[k]);
			return p;
		};
		auto put = [&](const Place &p, double c) {
			places[worst] = p;
			costs[worst] = c;
		};
		const Place over = along(-1);
		const double over_cost = cost(over);
		if (over_cost < costs[best]) {
			const Place further = along(-2);
			const double further_cost = cost(further);
			further_cost < over_cost ? put(further, further_cost) : put(over, over_cost);
		} else if (over_cost < costs[order[3]]) {
			put(over, over_cost);
		} else {
			const Place nearer = along(over_cost < costs[worst] ? -0.5 : 0.5);
			const double nearer_cost = cost(nearer);
			if (nearer_cost < std::min(over_cost, costs[worst])) {
				put(nearer, nearer_cost);
				continue;
			}
			for (int i = 0; i < 5; i++) {
				if (i == best)
					continue;
				for (int k = 0; k < 4; k++)
					places[i][k] = (places[i][k] + places[best][k]) / 2;
				costs[i] = cost(places[i]);
			}
		}
	}
	const size_t best = size_t(std::min_element(costs.begin(), costs.end()) - costs.begin());
	if (costs[best] >= 1e3)
		return -1;
	spec = apply(places[best]);
	misses(spec, target); // Finds where its valves choke.
	return std::sqrt(costs[best]);
}

namespace {
struct BuiltIn {
	const char *name;
	double boost_bar;
	std::vector<CfdPoint> points;
};
} // namespace

bool built_in_curve(const EngineSpec &spec, CfdCurve &to) {
	static const std::vector<BuiltIn> all = {
#include "built_in_curves.inc"
	};
	for (const BuiltIn &each : all) {
		EngineSpec built;
		if (spec.name != each.name || !find_preset(each.name, built))
			continue;
		// How it sounds makes no difference to the dyno, but anything else does.
		built.voice = spec.voice;
		if (to_json(built) != to_json(spec))
			return false;
		to.points = each.points;
		to.boost_bar = each.boost_bar;
		return true;
	}
	return false;
}

} // namespace ngen
