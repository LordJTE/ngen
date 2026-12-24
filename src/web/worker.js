// Runs the engine beside the page: the sound is made here, a little ahead, and sent straight to the
// speaker's own thread. The packed page puts NgenCore above this.
let core, call, port = null, rate = 48000, loaded = false;
let ahead = 0, sent = 0, played = 0, timer = 0, frames = 0, busy = 0, made = 0;

const text = (name, types = [], args = []) => JSON.parse(core.ccall(name, 'string', types, args));
const load = (spec, curve, mass, keep) => text('ngen_load', ['string', 'string', 'number', 'number', 'number'],
	[JSON.stringify(spec), curve ? JSON.stringify(curve) : '', rate, mass, keep ? 1 : 0]);

function fill() {
	if (!loaded || !port) return;
	// At most a few steps at once, so that the pedals still get through on a slow phone.
	const start = performance.now();
	let steps = 0;
	while (sent - played < ahead && steps < 12) {
		const count = core._ngen_step();
		if (!count) return;
		const from = core._ngen_samples() >> 2;
		const sound = core.HEAPF32.slice(from, from + count);
		port.postMessage(sound, [sound.buffer]);
		sent += count;
		made += count;
		steps++;
	}
	busy += performance.now() - start;
	if (steps && ++frames % 2 == 0) show();
}

function show() {
	const size = core._ngen_look(), at = core._ngen_shown() >> 2;
	const look = core.HEAPF32.slice(at, at + size);
	postMessage({ look, load: made ? busy / (made / rate * 1000) : 0 }, [look.buffer]);
	if (made > rate) made = busy = 0;
}

// How much of the time one second of this engine takes, to pick a rate that the phone can keep up with.
function pick(spec) {
	// Of the sounds this one is the heaviest, and the rate has to be right for all.
	text('ngen_sound', ['number'], [2]);
	for (rate of [48000, 32000, 24000]) {
		load(spec, null, 1300);
		core._ngen_drive(1, 0, 0, 0, 0, 0, 1, 0, 0, 0);
		for (let i = 0; i < 12; i++) core._ngen_step();
		const start = performance.now();
		for (let i = 0; i < 36; i++) core._ngen_step();
		if (performance.now() - start < 300 * 0.55) break;
	}
	text('ngen_sound', ['number'], [0]);
	return rate;
}

const jobs = {
	pick: m => ({ rate: pick(m.spec) }),
	presets: () => ({ presets: text('ngen_presets') }),
	load(m) {
		const engine = load(m.spec, m.curve, m.mass, m.keep);
		loaded = loaded || !engine.error;
		if (loaded && !port) {
			// Something to see behind the start button.
			for (let i = 0; i < 20; i++) core._ngen_step();
			show();
		}
		return { engine };
	},
	async sweep(m) {
		// In steps, so that the page and its sound get a turn in between where there are no workers.
		const curve = { points: [] }, steps = 10;
		let bad = 0;
		for (let i = 0; i < steps; i++) {
			const part = text('ngen_sweep', ['string', 'number', 'number'], [JSON.stringify(m.spec), i, steps]);
			// One that went wrong leaves a gap, and the curve goes straight over it.
			if (part.error) { if (++bad > 4) return part; continue; }
			curve.boost = part.boost;
			curve.points.push(...part.points);
			await new Promise(done => setTimeout(done, 30));
			if (stopped()) return { error: 'stopped' };
		}
		return { curve };
	},
	body(m) {
		const body = text('ngen_body', ['string'], [JSON.stringify(m.spec)]);
		if (body.error) return body;
		const from = core._ngen_corners() >> 2;
		body.corners = core.HEAPF32.slice(from, from + body.numbers);
		return { body };
	},
	plan: m => text('ngen_plan', ['string'], [JSON.stringify(m.plan)]),
	loudness: m => text('ngen_loudness', ['string'], [JSON.stringify(m.spec)]),
	curve: m => text('ngen_use_curve', ['string'], [JSON.stringify(m.curve)]),
	mode: m => text('ngen_mode', ['number'], [m.preset ? 1 : 0]),
	sound: m => text('ngen_sound', ['number'], [m.sound]),
	turbo(m) { core._ngen_turbo(m.share); },
	recordings(m) { core._ngen_recordings(m.share); },
	rate(m) { rate = m.rate; },
	speaker(m) {
		port = m.port;
		ahead = m.ahead;
		sent = played = 0;
		port.onmessage = e => {
			played = e.data.played;
			if (e.data.ran_dry) ahead = Math.min(ahead * 1.25, rate * 0.25);
			fill();
		};
		clearInterval(timer);
		timer = setInterval(fill, 8);
	},
	drive(m) {
		call(...m.d);
	},
};

const ready = NgenCore().then(made => {
	core = made;
	call = core._ngen_drive;
});
onmessage = async e => {
	await ready;
	const { id, job, ...rest } = e.data;
	let result;
	try {
		result = await jobs[job](rest);
	} catch (error) {
		result = { error: String(error) };
	}
	if (id) postMessage({ id, ...result });
};
