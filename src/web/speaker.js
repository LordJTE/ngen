// On the browser's sound thread. Passes on what the worker made, and says how far it got. When the phone
// was busy with something else and nothing came in time, it goes on with the last few turns of the engine
// until there is more, because a hole is heard at once and a note that is held for a moment is not.
class Speaker extends AudioWorkletProcessor {
	constructor() {
		super();
		this.blocks = [];
		this.at = this.played = this.count = this.held = 0;
		this.waiting = true;
		this.past = new Float32Array(Math.ceil(sampleRate * 0.12)); // What was heard last, as a ring.
		this.now = 0;
		this.turn = this.held_for = 0; // How long the piece is that it repeats, and since when.
		this.loud = 0; // How much of the repeated piece is heard: 1 in a hole, and then it fades away.
		this.port.onmessage = e => {
			this.worker = e.data.worker;
			this.enough = e.data.enough;
			this.worker.onmessage = m => {
				if (typeof m.data == 'number') { this.enough = m.data; return; }
				this.blocks.push(m.data);
				this.held += m.data.length;
			};
		};
	}
	// The length of the piece that joins best with itself, so between 9 and 50 ms.
	search() {
		const past = this.past, size = past.length, piece = Math.round(sampleRate * 0.012);
		let best = -Infinity, found = Math.round(sampleRate * 0.03);
		for (let late = Math.round(sampleRate * 0.009); late < sampleRate * 0.05; late += 2) {
			let both = 0, own = 1e-9;
			for (let i = 1; i <= piece; i += 3) {
				const a = past[(this.now - i + size) % size], b = past[(this.now - i - late + 2 * size) % size];
				both += a * b;
				own += b * b;
			}
			const fits = both / Math.sqrt(own);
			if (fits > best) { best = fits; found = late; }
		}
		return found;
	}
	process(inputs, outputs) {
		const out = outputs[0][0], size = this.past.length;
		if (!this.worker) return true;
		if (this.waiting && this.held >= this.enough) this.waiting = false;
		let dry = false;
		for (let i = 0; i < out.length; i++) {
			const block = this.waiting ? null : this.blocks[0];
			let sound = 0;
			if (block) {
				sound = block[this.at++];
				this.played++;
				this.held--;
				if (this.at == block.length) {
					this.blocks.shift();
					this.at = 0;
				}
				if (this.loud > 0) this.loud = Math.max(0, this.loud - 1 / (0.012 * sampleRate));
			} else if (!this.waiting) {
				dry = this.waiting = true;
				this.turn = this.search();
				this.held_for = 0;
				this.loud = 1;
			}
			if (this.loud > 0) {
				// After a fifth of a second it dies down: by then the phone is really stuck.
				const fade = Math.min(1, Math.exp((0.2 - this.held_for++ / sampleRate) / 0.08));
				const again = this.past[(this.now - this.turn + size) % size];
				this.past[this.now] = again + (1 - this.loud) * (sound - again);
				sound = this.loud * fade * again + (1 - this.loud) * sound;
			} else this.past[this.now] = sound;
			this.now = (this.now + 1) % size;
			out[i] = sound;
		}
		for (let c = 1; c < outputs[0].length; c++) outputs[0][c].set(out);
		if (dry || ++this.count % 3 == 0) this.worker.postMessage({ played: this.played, ran_dry: dry });
		return true;
	}
}
registerProcessor('speaker', Speaker);
