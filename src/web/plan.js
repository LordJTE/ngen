// The choices for an engine of one's own, see src/core/engine_plan.hpp. Everything else follows from them.
const rotary = p => p.shape == 'rotary', piston = p => !rotary(p), diesel = p => p.fuel == 'diesel' && piston(p);
const can_two_stroke = p => !['w', 'radial', 'rotary'].includes(p.shape), two_stroke = p => p.strokes == 2 && can_two_stroke(p), ported = p => two_stroke(p) && !diesel(p);
const FEEDS = { airbox: 'One throttle', trumpets: 'A trumpet each', turbo: 'Turbo', roots: 'Roots supercharger', screw: 'Screw supercharger', centrifugal: 'Centrifugal supercharger' };
const feeds = p => two_stroke(p) && diesel(p) ? ['roots', 'screw'] : Object.keys(FEEDS).filter(f => f != 'trumpets' || !rotary(p));
const chambers = p => ported(p) && p.chambers && p.breathing != 'turbo';
const splits = p => (rotary(p) ? p.rotors : p.cylinders) > 1;
const COUNTS = { inline: [1, 2, 3, 4, 5, 6, 8], vr: [4, 5, 6], w: [8, 12, 16], radial: [3, 5, 7, 9, 14] }, OF_V = [2, 4, 6, 8, 10, 12, 16];
const LISTS = [
	{ id: 'shape', name: 'Shape', of: () => [['inline', 'In one row'], ['v45', 'V of 45 degrees'], ['v60', 'V of 60 degrees'], ['v72', 'V of 72 degrees'], ['v90', 'V of 90 degrees'], ['vr', 'VR, a very narrow V'], ['w', 'W, two narrow Vs'], ['flat', 'Flat'], ['radial', 'Radial, a star'], ['rotary', 'Rotary (Wankel)']] },
	{ id: 'cylinders', name: 'Cylinders', fits: piston, of: p => (COUNTS[p.shape] ?? OF_V.filter(n => n <= (ported(p) ? 8 : 16))).map(n => [n, n]) },
	{ id: 'rotors', name: 'Rotors', fits: rotary, of: () => [1, 2, 3, 4].map(n => [n, n]) },
	{ id: 'ports', name: 'Ports', fits: rotary, of: () => [['side', 'Side: calm'], ['bridge', 'Bridge: lumpy idle'], ['peripheral', 'Peripheral: racing']] },
	{ id: 'fuel', name: 'Fuel', fits: piston, of: () => [['petrol', 'Petrol'], ['diesel', 'Diesel']] },
	{ id: 'strokes', name: 'Cycle', fits: can_two_stroke, of: () => [[4, 'Four stroke'], [2, 'Two stroke']] },
	{ id: 'cross_plane', name: 'Crank', fits: p => !two_stroke(p) && p.shape == 'v90' && p.cylinders == 8, of: () => [[true, 'Cross: burbles'], [false, 'Flat: screams']] },
	{ id: 'breathing', name: 'Intake', of: p => feeds(p).map(f => [f, FEEDS[f]]) },
	{ id: 'turbo', name: 'Turbo', fits: p => p.breathing == 'turbo', of: p => [['fits', 'One that fits'], ['small', 'Small'], ['big', 'Big'], ...(splits(p) ? [['twin', 'Twin turbo'], ['twin_scroll', 'Twin scroll']] : [])] },
	{ id: 'valve', name: 'Blow-off valve', fits: p => p.breathing == 'turbo', of: () => [['open', 'Open'], ['recirculating', 'Recirculating'], ['none', 'None: flutters']] },
	{ id: 'chambers', name: 'Exhaust', fits: p => ported(p) && p.breathing != 'turbo', of: () => [[true, 'Expansion chambers'], [false, 'Plain pipes']] },
	{ id: 'two_exhausts', name: 'Exhausts', fits: p => !chambers(p) && (p.shape[0] == 'v' && p.shape != 'vr' || p.shape == 'w' || p.shape == 'flat'), of: () => [[true, 'One for each side'], [false, 'One']] },
];
const mm = v => Math.round(v) + ' mm', cm = v => Math.round(v) + ' cm';
const SIZES = [
	{ id: 'boost_bar', name: 'Boost', min: 0.2, max: 2, step: 0.05, show: v => v.toFixed(2) + ' bar', fits: p => p.breathing != 'airbox' && p.breathing != 'trumpets' },
	{ id: 'bore_mm', name: 'Bore', min: 40, max: 140, step: 1, show: mm, fits: piston },
	{ id: 'stroke_mm', name: 'Stroke', min: 35, max: 150, step: 1, show: mm, fits: piston },
	{ id: 'rotor_width_mm', name: 'Rotor width', min: 50, max: 100, step: 1, show: mm, fits: rotary },
	// The pistons can go 26 metres in a second, and those of a diesel 15.
	{ id: 'redline_rpm', name: 'Most revs', min: p => rotary(p) ? 5000 : diesel(p) ? 1800 : 3000, max: p => rotary(p) ? 11000 : diesel(p) ? Math.min(5500, Math.floor(4500 / p.stroke_mm) * 100) : Math.min(20000, Math.floor(7800 / p.stroke_mm) * 100), step: 100, show: v => Math.round(v) + ' rpm' },
	{ id: 'compression', name: 'Compression', min: p => rotary(p) || ported(p) ? 7 : diesel(p) ? two_stroke(p) ? 15 : 14 : 6, max: p => rotary(p) ? 11 : diesel(p) ? 22 : ported(p) ? 16 : 14, step: 0.1, show: v => v.toFixed(1) + ' : 1' },
	{ id: 'intake_cm', name: 'Intake pipes', min: 5, max: 80, step: 1, show: cm },
	{ id: 'header_cm', name: 'Headers', min: 10, max: 120, step: 1, show: cm, fits: p => !chambers(p) },
	{ id: 'tuned', name: 'Chambers made for', min: 0.5, max: 1.1, step: 0.01, show: v => percent(v) + ' of most revs', fits: chambers },
	{ id: 'uneven', name: 'Uneven headers', min: 0, max: 1, step: 0.05, show: percent, fits: p => piston(p) ? !chambers(p) || p.cylinders > 1 : p.rotors > 1 },
	{ id: 'header_width', name: 'Header width', min: 0.5, max: 2, step: 0.05, show: percent },
	{ id: 'tail_m', name: 'Exhaust', min: 0.3, max: 4, step: 0.1, show: v => v.toFixed(1) + ' m' },
	{ id: 'tail_width', name: 'Exhaust width', min: 0.4, max: 2, step: 0.05, show: percent },
];
const limit = (p, end) => typeof end == 'function' ? end(p) : end;
// After another choice, some of the others may not fit any more.
function put_right(p) {
	for (const l of LISTS) {
		if (l.fits && !l.fits(p)) continue;
		const all = l.of(p).map(c => c[0]);
		if (!all.includes(p[l.id])) p[l.id] = typeof p[l.id] == 'number' ? all.reduce((a, b) => Math.abs(b - p[l.id]) < Math.abs(a - p[l.id]) ? b : a) : all[0];
	}
	for (const s of SIZES) if (!s.fits || s.fits(p)) p[s.id] = Math.min(limit(p, s.max), Math.max(limit(p, s.min), p[s.id]));
}
