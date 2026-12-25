// The page's sound at another rate than that of the speaker: the pitch has to stay, and nothing may click.
//     node web_rate_test.js
// The worker brings its sound to the rate of the speaker before it sends it, so what plays it must not do that again.
const fs = require('fs'), path = require('path'), vm = require('vm');
const code = fs.readFileSync(path.join(__dirname, '../src/web/worker.js'), 'utf8');
const HZ = 440, SECONDS = 1;
let wrong = 0;
(async () => {
	for (const [rate, heard] of [[48000, 48000], [32000, 48000], [24000, 48000], [24000, 44100], [48000, 44100], [32000, 32000]]) {
		// An engine that plays one plain note, louder on the left.
		const HEAPF32 = new Float32Array(4096);
		let at = 0;
		const core = {
			HEAPF32, ccall: () => '{}', _ngen_drive() {}, _ngen_look: () => 0, _ngen_shown: () => 0, _ngen_samples: () => 0, _ngen_right: () => 8192,
			_ngen_step() {
				const count = rate / 120 | 0;
				for (let i = 0; i < count; i++, at++) {
					HEAPF32[i] = 0.8 * Math.sin(2 * Math.PI * HZ * at / rate);
					HEAPF32[2048 + i] = 0.4 * Math.sin(2 * Math.PI * HZ * at / rate);
				}
				return count;
			},
		};
		const world = vm.createContext({ NgenCore: async () => core, performance, postMessage() {}, setInterval() {}, clearInterval() {}, setTimeout, Float32Array, onmessage: null });
		vm.runInContext(code, world);
		const ears = [[], []];
		const port = { postMessage(m) { if (typeof m == 'number') return; const half = m.length / 2; ears[0].push(...m.subarray(0, half)); ears[1].push(...m.subarray(half)); } };
		await world.onmessage({ data: { job: 'rate', rate } });
		await world.onmessage({ data: { job: 'load', spec: {} } });
		at = 0; // It made a few steps to look at.
		await world.onmessage({ data: { job: 'speaker', port, ahead: heard * 0.1, rate: heard } });
		while (ears[0].length < heard * SECONDS) port.onmessage({ data: { played: ears[0].length } });
		let off = 0;
		for (const [ear, loud] of [[0, 0.8], [1, 0.4]]) {
			// The phase of the note after the first samples, which come out a moment late.
			const late = rate == heard ? 0 : 2 / rate;
			for (let i = 200; i < heard * SECONDS; i++) off = Math.max(off, Math.abs(ears[ear][i] - loud * Math.sin(2 * Math.PI * HZ * (i / heard - late))));
		}
		const fine = off < 0.02;
		console.log(`${fine ? 'ok   ' : 'WRONG'} ${rate} played at ${heard}: off by ${off.toFixed(4)} at most`);
		wrong += !fine;
	}
	process.exit(wrong ? 1 : 0);
})();
