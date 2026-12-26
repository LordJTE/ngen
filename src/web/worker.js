// Runs the engine beside the page: the sound is made here, a little ahead, and sent straight to the
// speaker's own thread. The packed page puts NgenCore above this.
let core, call, port = null, rate = 48000, loaded = false;
let ahead = 0, sent = 0, played = 0, timer = 0, frames = 0, busy = 0, made = 0;
// The speaker keeps the rate that it started with, the engine may have to go lower.
let heard = 48000, between = 0, before = [[0, 0, 0], [0, 0, 0]], dries = [], heavy = 0, holes = 0, load_now = 0;

const text = (name, types = [], args = []) => JSON.parse(core.ccall(name, 'string', types, args));
// The same for those that make a file: its bytes come along.
const file = (...how) => {
	const made = text(...how), at = made.error ? 0 : core._ngen_file();
	return made.error ? made : { ...made, bytes: core.HEAPU8.slice(at, at + made.size) };
};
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
		const sound = to_speaker([core._ngen_samples(), core._ngen_right()].map(at => core.HEAPF32.subarray(at >> 2, (at >> 2) + count)));
		sent += sound.length / 2; // Before it is given away, because then it is empty.
		port.postMessage(sound, [sound.buffer]);
		made += count;
		steps++;
	}
	busy += performance.now() - start;
	if (steps && ++frames % 2 == 0) show();
}

// One block for the speaker: first all of the left ear, then all of the right one. From the rate of the
// engine to that of the speaker it goes with a curve through four samples.
function to_speaker(ears) {
	const count = ears[0].length;
	if (rate == heard) {
		const block = new Float32Array(2 * count);
		ears.forEach((ear, n) => block.set(ear, n * count));
		return block;
	}
	const step = rate / heard, out = [];
	let at;
	ears.forEach((ear, n) => {
		const all = [...before[n], ...ear];
		for (at = between; at < count; at += step) {
			const i = Math.floor(at), t = at - i, a = all[i], b = all[i + 1], c = all[i + 2], d = all[i + 3];
			out.push(b + 0.5 * t * (c - a + t * (2 * a - 5 * b + 4 * c - d + t * (3 * (b - c) + d - a))));
		}
		before[n] = all.slice(-3);
	});
	between = at - count;
	return new Float32Array(out);
}

// A phone gets slower when it is warm, long after the rate was picked. Then fewer samples have to do.
function ease() {
	const lower = { 48000: 32000, 32000: 24000 }[rate];
	if (!lower) return;
	if (text('ngen_rate', ['number'], [lower]).error) return;
	rate = lower;
	between = heavy = 0;
	before = [[0, 0, 0], [0, 0, 0]];
	dries = [];
}

// What is in store is how late the pedals are heard. So it keeps as little as this phone can do with: it
// starts careful, and looks every two seconds how much was not needed in the last eight.
let least = Infinity, looked = 0, lowest = 0, spares = [];
function tune(left, most) {
	least = Math.min(least, left);
	if (played - looked < heard * 2 || least == Infinity) return;
	looked = played;
	spares = [...spares.slice(-3), least - heard * 0.025];
	least = Infinity;
	const spare = Math.min(...spares);
	const wanted = Math.min(most, Math.max(lowest, ahead - spare * (spare > 0 ? 0.4 : 1)));
	if (Math.abs(wanted - ahead) < heard * 0.002) return;
	spares = spares.map(s => s + wanted - ahead);
	ahead = wanted;
	port.postMessage(Math.round(ahead * 0.5));
}

function show() {
	const size = core._ngen_look(), at = core._ngen_shown() >> 2;
	const look = core.HEAPF32.slice(at, at + size);
	if (made > rate) {
		load_now = busy / (made / rate * 1000);
		made = busy = 0;
		heavy = load_now > 0.8 ? heavy + 1 : 0;
		if (heavy >= 2 && port) ease();
	}
	postMessage({ look, load: load_now, holes }, [look.buffer]);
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
	loops: m => text('ngen_loops', ['string'], [JSON.stringify(m.spec)]),
	loop: m => file('ngen_loop', ['string', 'number', 'number', 'number', 'number', 'number'], [JSON.stringify(m.spec), m.which, ...m.heard]),
	pack(m) {
		for (const { name, bytes } of m.files) {
			const at = core._malloc(bytes.length);
			core.HEAPU8.set(bytes, at);
			core.ccall('ngen_pack_add', null, ['string', 'number', 'number'], [name, at, bytes.length]);
			core._free(at);
		}
		return file('ngen_pack', ['string', 'number', 'number', 'number', 'number'], [JSON.stringify(m.spec), ...m.heard]);
	},
	curve: m => text('ngen_use_curve', ['string'], [JSON.stringify(m.curve)]),
	mode: m => text('ngen_mode', ['number'], [m.preset ? 1 : 0]),
	sound: m => text('ngen_sound', ['number'], [m.sound]),
	place: m => text('ngen_place', ['number'], [m.place]),
	wind(m) { core._ngen_wind(m.share); },
	health(m) { core._ngen_health(m.condition, m.misfire, m.radiator); },
	tyres(m) { core._ngen_tyres(m.share); },
	gears(m) { core._ngen_gears(m.share); },
	turbo(m) { core._ngen_turbo(m.share); },
	screamer(m) { core._ngen_screamer(m.share); },
	recordings(m) { core._ngen_recordings(m.share); },
	rate(m) { rate = m.rate; },
	speaker(m) {
		port = m.port;
		ahead = m.ahead;
		heard = m.rate;
		sent = played = looked = 0;
		least = Infinity;
		spares = [];
		lowest = heard * 0.045;
		const most = Math.max(m.ahead, heard * 0.3);
		port.onmessage = e => {
			played = e.data.played;
			if (e.data.ran_dry) {
				holes++;
				// Never as little as this again.
				lowest = Math.min(Math.max(lowest, ahead * 1.2), most);
				ahead = Math.min(ahead * 1.5, most);
				looked = played;
				least = Infinity;
				spares = [];
				port.postMessage(Math.round(ahead * 0.5));
				// Again and again, with that much in store, means that it can't keep up.
				const now = performance.now();
				dries = [...dries.filter(t => now - t < 8000), now];
				if (dries.length >= 5) ease();
			} else if (e.data.least !== undefined) tune(e.data.least, most);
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
