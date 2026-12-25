// On the browser's sound thread. Passes on what the worker made, and says how far it got. When the phone
// was busy with something else and nothing came in time, it goes on with the last few turns of the engine
// until there is more, because a hole is heard at once and a note that is held for a moment is not.
// Every block has first all of the left ear, and then all of the right one.
class Speaker extends AudioWorkletProcessor {
	constructor() {
		super();
		this.blocks = [];
		this.at = this.played = this.count = this.held = 0;
		this.least = Infinity; // How little there was left since it last told the worker.
		this.waiting = true;
		// What each ear heard last, as a ring.
		this.past = [0, 1].map(() => new Float32Array(Math.ceil(sampleRate * 0.12)));
		this.now = 0;
		this.turn = this.held_for = 0; // How long the piece is that it repeats, and since when.
		this.loud = 0; // How much of the repeated piece is heard: 1 in a hole, and then it fades away.
		this.port.onmessage = e => {
			this.worker = e.data.worker;
			this.enough = e.data.enough;
			this.worker.onmessage = m => {
				if (typeof m.data == 'number') { this.enough = m.data; return; }
				this.blocks.push(m.data);
				this.held += m.data.length / 2;
			};
		};
	}
	// The length of the piece that joins best with itself, so between 9 and 50 ms. The same for both ears.
	search() {
		const [left, right] = this.past, size = left.length, piece = Math.round(sampleRate * 0.012);
		let best = -Infinity, found = Math.round(sampleRate * 0.03);
		for (let late = Math.round(sampleRate * 0.009); late < sampleRate * 0.05; late += 2) {
			let both = 0, own = 1e-9;
			for (let i = 1; i <= piece; i += 3) {
				const x = (this.now - i + size) % size, y = (this.now - i - late + 2 * size) % size;
				const a = left[x] + right[x], b = left[y] + right[y];
				both += a * b;
				own += b * b;
			}
			const fits = both / Math.sqrt(own);
			if (fits > best) { best = fits; found = late; }
		}
		return found;
	}
	process(inputs, outputs) {
		const [left, right] = outputs[0], [past_left, past_right] = this.past, size = past_left.length;
		if (!this.worker) return true;
		if (this.waiting && this.held >= this.enough) this.waiting = false;
		let dry = false;
		for (let i = 0; i < left.length; i++) {
			const block = this.waiting ? null : this.blocks[0];
			let one = 0, two = 0;
			if (block) {
				two = block[this.at + block.length / 2];
				one = block[this.at++];
				this.played++;
				this.held--;
				if (this.at == block.length / 2) {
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
				const from = (this.now - this.turn + size) % size, new_part = 1 - this.loud;
				const again = past_left[from], again_two = past_right[from];
				past_left[this.now] = again + new_part * (one - again);
				past_right[this.now] = again_two + new_part * (two - again_two);
				one = this.loud * fade * again + new_part * one;
				two = this.loud * fade * again_two + new_part * two;
			} else {
				past_left[this.now] = one;
				past_right[this.now] = two;
			}
			this.now = (this.now + 1) % size;
			left[i] = one;
			right[i] = two;
		}
		if (!this.waiting) this.least = Math.min(this.least, this.held);
		if (dry || ++this.count % 3 == 0) {
			this.worker.postMessage({ played: this.played, ran_dry: dry, least: this.least });
			this.least = Infinity;
		}
		return true;
	}
}
registerProcessor('speaker', Speaker);
