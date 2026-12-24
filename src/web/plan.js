// The choices for an engine of one's own, see src/core/engine_plan.hpp. Everything else follows from them.
const LISTS = [
	{ id: 'shape', name: 'Shape', of: () => [['inline', 'In one row'], ['v60', 'V of 60 degrees'], ['v72', 'V of 72 degrees'], ['v90', 'V of 90 degrees'], ['flat', 'Flat']] },
	{ id: 'cylinders', name: 'Cylinders', of: p => (p.shape == 'inline' ? [1, 2, 3, 4, 5, 6, 8] : [2, 4, 6, 8, 10, 12]).map(n => [n, n]) },
	{ id: 'cross_plane', name: 'Crank', fits: p => p.shape == 'v90' && p.cylinders == 8, of: () => [[true, 'Cross: burbles'], [false, 'Flat: screams']] },
	{ id: 'breathing', name: 'Intake', of: () => [['turbo', 'Turbo'], ['airbox', 'One throttle'], ['trumpets', 'A trumpet each']] },
	{ id: 'two_exhausts', name: 'Exhausts', fits: p => p.shape != 'inline', of: () => [[true, 'One for each side'], [false, 'One']] },
];
const mm = v => Math.round(v) + ' mm', cm = v => Math.round(v) + ' cm';
const SIZES = [
	{ id: 'boost_bar', name: 'Boost', min: 0.2, max: 2, step: 0.05, show: v => v.toFixed(2) + ' bar', fits: p => p.breathing == 'turbo' },
	{ id: 'bore_mm', name: 'Bore', min: 40, max: 140, step: 1, show: mm },
	{ id: 'stroke_mm', name: 'Stroke', min: 35, max: 150, step: 1, show: mm },
	// The pistons can go 26 metres in a second.
	{ id: 'redline_rpm', name: 'Most revs', min: 3000, max: p => Math.min(20000, Math.floor(7800 / p.stroke_mm) * 100), step: 100, show: v => Math.round(v) + ' rpm' },
	{ id: 'compression', name: 'Compression', min: 6, max: 14, step: 0.1, show: v => v.toFixed(1) + ' : 1' },
	{ id: 'intake_cm', name: 'Intake pipes', min: 5, max: 80, step: 1, show: cm },
	{ id: 'header_cm', name: 'Headers', min: 10, max: 120, step: 1, show: cm },
	{ id: 'uneven', name: 'Uneven headers', min: 0, max: 1, step: 0.05, show: percent },
	{ id: 'header_width', name: 'Header width', min: 0.5, max: 2, step: 0.05, show: percent },
	{ id: 'tail_m', name: 'Exhaust', min: 0.3, max: 4, step: 0.1, show: v => v.toFixed(1) + ' m' },
	{ id: 'tail_width', name: 'Exhaust width', min: 0.4, max: 2, step: 0.05, show: percent },
];
