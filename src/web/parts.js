// The sliders of the page. Each one changes a copy of the engine as it was built: `of` is where it
// starts, and `put` builds it in.
// The ports in the housings of a rotary are no pipes that one can change.
const pipes = spec => spec.exhaust.filter(p => p.cm2 > 0 && !(spec.block.rotors > 0 && p.kind == 'primary'));
const ends = spec => spec.exhaust.filter(p => p.kind == 'tail' || p.kind == 'open' || p.kind == 'chamber');
const percent = v => Math.round(100 * v) + '%';
// 1 is as built, 0 only a pipe, and 2 a big box. The live engine evens out how loud it is, so what a
// silencer takes away has to come off its trim as well.
function silence(spec, v) {
	const less = Math.min(v, 1), more = Math.max(v - 1, 0);
	for (const p of ends(spec)) {
		if (p.kind == 'chamber') {
			p.wool = Math.max(0.01, (p.wool ?? 63) * less + 3000 * more * more);
		} else if (p.kind == 'tail') {
			p.wool = Math.max(0.01, (p.wool ?? 63) * less + 3000 * more * more);
			p.chamber_litres = (p.chamber_litres ?? 0) * less + 14 * more;
			if (p.second_m > 0) p.second_litres = Math.max(0.2, p.second_litres * less);
		} else p.soak = (p.soak ?? 0) * less + 1500 * more * more;
	}
	const loud = (1.3 - 0.3 * less) * (1 - 0.7 * more);
	spec.voice.trim *= loud;
	// The realistic sound goes with the root of this one.
	if (spec.voice.real_top) spec.voice.real_top /= loud * loud;
	spec.voice.hiss_tail *= 1 - 0.7 * more;
}
const PARTS = [
	{ id: 'boost', name: 'Boost', min: 0.2, max: 2, step: 0.05, of: s => s.turbo.boost_bar, show: v => v.toFixed(2) + ' bar', fits: s => s.turbo.boost_bar > 0, put: (s, v) => { s.turbo.boost_bar = v; } },
	{ id: 'squeeze', name: 'Compression', min: 6, max: 14, step: 0.1, of: s => s.block.compression, show: v => v.toFixed(1) + ' : 1', fits: s => !s.block.diesel, put: (s, v) => { s.block.compression = v; } },
	// Mostly the intake closes later: that loses air at low revs and gains some at high ones.
	{ id: 'cam', name: 'Cams open longer', rotary: 'Ports open longer', min: -30, max: 40, step: 2, of: () => 0, show: v => (v > 0 ? '+' : '') + v + '°', put: (s, v) => { if (s.block.two_stroke) { s.valves.intake_opens -= v * 0.15; s.valves.intake_closes += v * 0.15; s.valves.exhaust_opens -= v * 0.25; s.valves.exhaust_closes += v * 0.25; return; } s.valves.intake_opens -= v * 0.15; s.valves.intake_closes += v * 0.6; s.valves.exhaust_opens -= v * 0.15; s.valves.exhaust_closes += v * 0.1; } },
	{ id: 'runner', name: 'Intake length', min: 0.5, max: 2, step: 0.05, of: () => 1, show: percent, put: (s, v) => { s.intake.runner_m *= v; if (s.block.two_stroke) s.intake.mouth_m *= v; } },
	{ id: 'width', name: 'Exhaust area', min: 0.4, max: 2, step: 0.05, of: () => 1, show: percent, put: (s, v) => { for (const p of pipes(s)) { p.cm2 *= v; if (p.end_cm2) p.end_cm2 *= v; } } },
	{ id: 'silence', name: 'Silencer', min: 0, max: 2, step: 0.05, of: () => 1, show: v => v ? percent(v) : 'straight pipe', put: silence },
	{ id: 'pops', name: 'Pops and bangs', min: 0, max: 1, step: 0.05, of: s => s.voice.pops, show: v => v ? percent(v) : 'none', fits: s => !s.block.diesel && !s.block.two_stroke, put: (s, v) => { s.voice.pops = v; s.drive.pop_chance = v; } },
];
if (typeof module != 'undefined') module.exports = PARTS;
