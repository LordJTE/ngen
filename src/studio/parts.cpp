#include "parts.hpp"

#include <algorithm>
#include <cmath>

namespace ngen {

// 1 is as built, 0 only a pipe, and 2 a big box. The live engine evens out how loud it is, so what a
// silencer takes away has to come off its trim as well.
static void silence(EngineSpec &s, double v) {
	const double less = std::min(v, 1.0), more = std::max(v - 1, 0.0);
	for (ExhaustPart &p : s.exhaust) {
		if (p.kind == ExhaustPart::Tail) {
			p.wool = std::max(0.01, p.wool * less + 3000 * more * more);
			p.chamber_litres = p.chamber_litres * less + 14 * more;
			if (p.second_m > 0)
				p.second_litres = std::max(0.2, p.second_litres * less);
		} else if (p.kind == ExhaustPart::Chamber) {
			p.wool = std::max(0.01, p.wool * less + 3000 * more * more);
		} else if (p.kind == ExhaustPart::Open) {
			p.soak = p.soak * less + 1500 * more * more;
		}
	}
	const double loud = (1.3 - 0.3 * less) * (1 - 0.7 * more);
	s.voice.trim *= loud;
	// The realistic sound goes with the root of this one.
	s.voice.real_top /= loud * loud;
	s.voice.hiss_tail *= 1 - 0.7 * more;
}

const std::vector<Slider> &sliders() {
	static const auto always = [](const EngineSpec &) { return true; };
	static const auto petrol = [](const EngineSpec &s) { return !s.block.diesel; };
	static const auto popping = [](const EngineSpec &s) { return !s.block.diesel && !s.block.two_stroke; };
	static const auto one = [](const EngineSpec &) { return 1.0; };
	static const std::vector<Slider> all = {
		{ "Boost", "How hard the turbo or supercharger pushes. More air is more power, until the petrol knocks.", 0.2, 2, "%.2f bar", 1,
			[](const EngineSpec &s) { return s.turbo.boost_bar; }, [](const EngineSpec &s) { return s.turbo.boost_bar > 0; }, [](EngineSpec &s, double v) { s.turbo.boost_bar = v; } },
		{ "Compression", "Squeezes more work out of the same petrol. Too much of it with boost makes the engine knock.", 6, 14, "%.1f : 1", 1,
			[](const EngineSpec &s) { return s.block.compression; }, petrol, [](EngineSpec &s, double v) { s.block.compression = v; } },
		// Mostly the intake closes later: that loses air at low revs and gains some at high ones.
		{ "Cams open longer", "This gives up torque low down for power at the top, and idle roughly.", -30, 40, "%+.0f deg", 1,
			[](const EngineSpec &) { return 0.0; }, always, [](EngineSpec &s, double v) {
				if (s.block.two_stroke) { // The piston opens and closes its ports at the same place.
					s.valves.intake_opens -= v * 0.15, s.valves.intake_closes += v * 0.15;
					s.valves.exhaust_opens -= v * 0.25, s.valves.exhaust_closes += v * 0.25;
					return;
				}
				s.valves.intake_opens -= v * 0.15, s.valves.intake_closes += v * 0.6;
				s.valves.exhaust_opens -= v * 0.15, s.valves.exhaust_closes += v * 0.1;
			}, "Ports open longer" },
		{ "Intake length", "The moving air rams itself in. Long pipes do that at low revs, short ones at high revs.", 0.5, 2, "%.0f%%", 100, one, always,
			[](EngineSpec &s, double v) { s.intake.runner_m *= v; if (s.block.two_stroke) s.intake.mouth_m *= v; } },
		{ "Exhaust area", "Wide pipes breathe better at the top. Narrow ones choke the engine.", 0.4, 2, "%.0f%%", 100, one, always, [](EngineSpec &s, double v) {
				for (ExhaustPart &p : s.exhaust)
					// The ports in the housings of a rotary are no pipes that one can change.
					if (p.cm2 > 0 && !(s.block.rotors > 0 && p.kind == ExhaustPart::Primary))
						p.cm2 *= v, p.end_cm2 *= v;
			} },
		{ "Silencer", "0 is a straight pipe, and 200% a very quiet car.", 0, 2, "%.0f%%", 100, one, always, silence },
		{ "Pops and bangs", "Petrol that burns in the exhaust when you lift.", 0, 1, "%.0f%%", 100, [](const EngineSpec &s) { return s.voice.pops; }, popping,
			[](EngineSpec &s, double v) { s.voice.pops = s.drive.pop_chance = v; } },
	};
	return all;
}

EngineSpec with_parts(const EngineSpec &built, const std::vector<double> &values) {
	EngineSpec s = built;
	for (size_t i = 0; i < values.size() && i < sliders().size(); i++) {
		const Slider &slider = sliders()[i];
		// An untouched slider changes nothing at all, so that the built in dyno curve still counts.
		if (slider.fits(built) && std::fabs(values[i] - slider.of(built)) > 1e-6)
			slider.put(s, values[i]);
	}
	return s;
}

} // namespace ngen
