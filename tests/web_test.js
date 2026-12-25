// Drives every engine through the browser build, without a browser.
//     node web_test.js <ngen_web.js> [rate] [real|recorded]     (for the realistic sounds)
const path = require('path');
const make = require(path.resolve(process.argv[2]));
const rate = +(process.argv[3] || 48000);
(async () => {
	const core = await make();
	const text = (name, types = [], args = []) => JSON.parse(core.ccall(name, 'string', types, args));
	let wrong = 0, breaks = 0;
	const check = (fine, what) => { if (!fine) { console.log('WRONG', what); wrong++; } };
	check(text('ngen_load', ['string', 'string', 'number', 'number', 'number'], ['{ not json', '', rate, 1300, 0]).error, 'broken JSON is refused');
	text('ngen_sound', ['number'], [Math.max(0, ['gunkride', 'real', 'recorded'].indexOf(process.argv[4]))]);
	for (const spec of text('ngen_presets')) {
		const engine = text('ngen_load', ['string', 'string', 'number', 'number', 'number'], [JSON.stringify(spec), '', rate, 1300, 0]);
		check(!engine.error, spec.name + ' ' + engine.error);
		const body = text('ngen_body', ['string'], [JSON.stringify(spec)]), first = core._ngen_corners() >> 2;
		check(!body.error && body.parts.length > 5 && body.numbers == 6 * body.parts.reduce((sum, p) => sum + p.count, 0), `${spec.name} has an outside`);
		check(core.HEAPF32.subarray(first, first + body.numbers).every(v => Math.abs(v) < 5), `${spec.name} has an outside of its own size`);
		let loud = 0, power = 0, count = 0, bad = 0, most = 0;
		const play = seconds => {
			for (let i = 0; i < seconds * 120; i++) {
				const n = core._ngen_step(), from = core._ngen_samples() >> 2;
				for (const s of core.HEAPF32.subarray(from, from + n)) {
					if (!isFinite(s)) bad++;
					loud = Math.max(loud, Math.abs(s));
					power += s * s;
				}
				count += n;
				if (i % 2 == 0) core._ngen_look();
				const look = core._ngen_shown() >> 2;
				most = Math.max(most, core.HEAPF32[look]);
			}
		};
		const look = i => core.HEAPF32[(core._ngen_shown() >> 2) + i];
		const start = process.hrtime.bigint();
		core._ngen_drive(0, 0, 0, 0, 0, 0, 1, 0, 1, 0);
		play(1);
		check(look(0) > engine.idle * 0.8 && look(0) < engine.idle * 1.3, `${spec.name} idles at ${look(0)}`);
		core._ngen_drive(1, 0, 0, 1, 1, 0, 1, 0, 1, 0);
		play(8);
		const speed = look(14);
		check(speed > 5, `${spec.name} drives off, ${speed} m/s`);
		core._ngen_drive(0, 1, 0, 1, 1, 0, 1, 0, 1, 0);
		play(1);
		const share = Number(process.hrtime.bigint() - start) / 1e9 / (count / rate);
		check(look(14) < speed, spec.name + ' brakes');
		// Reverse while it still rolls forwards: it stops by itself, and then goes back.
		for (const automatic of [1, 0]) {
			core._ngen_drive(1, 0, 0, 1, automatic, 0, 1, 0, 1, 0);
			play(3);
			const before = look(14);
			core._ngen_drive(1, 0, 0, -1, automatic, 0, 1, 0, 1, 0);
			play(7);
			check(before > 2 && look(14) < -3 && look(13) == -1, `${spec.name} goes from ${before} to ${look(14)} m/s in reverse, automatic ${automatic}`);
		}
		// Stabs of the gas from idle, each at another moment.
		for (let i = 0; i < 12; i++) {
			core._ngen_drive(0, 0, 0, 0, 1, 0, 1, 0, 1, 0);
			play(0.5 + i * 0.013);
			core._ngen_drive(1, 0, 0, 0, 1, 0, 1, 0, 1, 0);
			play(0.25);
		}
		check(core._ngen_breaks() == breaks, `${spec.name} plays without a gap, ${core._ngen_breaks() - breaks} gaps`);
		breaks = core._ngen_breaks();
		check(!bad && loud <= 1 && Math.sqrt(power / count) > 0.03, `${spec.name} sounds: ${bad} bad, loudest ${loud}`);
		check(most <= engine.redline * 1.1, `${spec.name} stays under its limiter, ${most}`);
		console.log(`${spec.name.padEnd(18)} ${(100 * share).toFixed(0).padStart(3)}% of a core, ${(speed * 3.6).toFixed(0)} km/h after 8 s, loudest ${loud.toFixed(2)}`);
	}
	console.log(wrong ? `${wrong} wrong` : 'all fine');
	process.exit(wrong ? 1 : 0);
})();
