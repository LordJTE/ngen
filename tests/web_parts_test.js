// Moves every slider of the page to both ends while the car drives, and measures the engine each time.
//     node web_parts_test.js <ngen_web.js> <curves.json> <engine>...     (without engines it does all)
const path = require('path'), fs = require('fs');
const make = require(path.resolve(process.argv[2]));
const curves = JSON.parse(fs.readFileSync(process.argv[3]));
const PARTS = require('../src/web/parts.js');
const rate = +(process.env.RATE || 32000), STEPS = 5;
let wrong = 0, breaks = 0;
const check = (fine, what) => { if (!fine) { console.log('WRONG', what); wrong++; } };
(async () => {
	const core = await make();
	const text = (name, types = [], args = []) => JSON.parse(core.ccall(name, 'string', types, args));
	const load = (spec, curve, keep) => text('ngen_load', ['string', 'string', 'number', 'number', 'number'], [JSON.stringify(spec), JSON.stringify(curve), rate, 1250, keep]);
	const look = i => core.HEAPF32[(core._ngen_shown() >> 2) + i];
	const drive = (gas, brake, gear, key) => core._ngen_drive(gas, brake, 0, gear, 1, 0, key, 0, 1, 0);
	const play = seconds => {
		let power = 0, count = 0, edge = 0, last = 0;
		for (let i = 0; i < seconds * 120; i++) {
			const n = core._ngen_step(), from = core._ngen_samples() >> 2;
			for (const s of core.HEAPF32.subarray(from, from + n)) { power += s * s; edge += (s - last) ** 2; last = s; count++; }
		}
		core._ngen_look();
		return { rms: Math.sqrt(power / count), bright: Math.sqrt(edge / power) };
	};
	const measure = spec => {
		const got = [];
		for (let i = 0; i < STEPS; i++) {
			const part = text('ngen_sweep', ['string', 'number', 'number'], [JSON.stringify(spec), i, STEPS]);
			got.push(part.error ? NaN : Math.round(part.points[0][2] - part.points[0][4]));
		}
		return got;
	};
	const wanted = process.argv.slice(4);
	for (const spec of text('ngen_presets').filter(s => !wanted.length || wanted.includes(s.name))) {
		load(spec, curves[spec.name], 0);
		drive(0.6, 0, 1, 1);
		play(2.5);
		const usual = measure(spec), sound = play(0.5);
		const curve = {};
		console.log(`${spec.name}\n  as built ${usual.join(' ')}   sound ${sound.rms.toFixed(3)} ${sound.bright.toFixed(2)}`);
		for (const part of PARTS.filter(p => !p.fits || p.fits(spec))) {
			for (const value of [part.min, part.max]) {
				const name = `${spec.name} ${part.id} ${value}`, changed = structuredClone(spec);
				part.put(changed, value);
				const speed = look(14), rpm = look(0);
				const answer = load(changed, curves[spec.name], 1);
				check(!answer.error, `${name}: ${answer.error}`);
				play(1 / 60);
				check(Math.abs(look(14) - speed) < 1 && Math.abs(look(0) - rpm) < 0.2 * rpm, `${name} goes on driving, ${rpm.toFixed(0)} to ${look(0).toFixed(0)} rpm`);
				const now = play(0.6), nm = measure(changed);
				check(now.rms > 0.02 && now.rms < 0.7, `${name} sounds, ${now.rms}`);
				check(nm.filter(isFinite).length >= STEPS - 1, `${name} can be measured: ${nm.join(' ')}`);
				curve[`${part.id} ${value}`] = nm;
				check(core._ngen_breaks() == breaks, `${name} plays without a gap`);
				breaks = core._ngen_breaks();
				check(look(10) == 0, `${name} doesn't stall`);
				console.log(`  ${(part.id + ' ' + value).padEnd(12)} ${nm.join(' ')}   sound ${now.rms.toFixed(3)} ${now.bright.toFixed(2)}`);
			}
		}
		const short = curve['cam -30'], long = curve['cam 40'];
		check(short[0] > long[0], `${spec.name}: short cams pull better at low revs`);
		check(long[STEPS - 1] > short[STEPS - 1], `${spec.name}: long cams pull better at high revs, ${long} and ${short}`);
		load(spec, curves[spec.name], 0);
		drive(0, 0, 0, 0);
		play(7);
		const off = play(1).rms;
		check(off < 1e-4, `${spec.name} is silent when it is off, ${off}`);
	}
	console.log(wrong ? wrong + ' wrong' : 'all fine');
	process.exit(wrong ? 1 : 0);
})();
