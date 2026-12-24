// On the browser's sound thread. Only passes on what the worker made, and says how far it got.
class Speaker extends AudioWorkletProcessor {
	constructor() {
		super();
		this.blocks = [];
		this.at = 0;
		this.played = 0;
		this.last = 0;
		this.waiting = true;
		this.count = 0;
		this.held = 0;
		this.port.onmessage = e => {
			this.worker = e.data.worker;
			this.enough = e.data.enough;
			this.worker.onmessage = m => {
				this.blocks.push(m.data);
				this.held += m.data.length;
			};
		};
	}
	process(inputs, outputs) {
		const out = outputs[0][0];
		if (!this.worker) return true;
		if (this.waiting && this.held >= this.enough) this.waiting = false;
		let dry = false;
		for (let i = 0; i < out.length; i++) {
			const block = this.waiting ? null : this.blocks[0];
			if (!block) {
				// Fades instead of clicking when the phone can't keep up.
				if (!this.waiting) dry = this.waiting = true;
				out[i] = this.last *= 0.995;
				continue;
			}
			out[i] = this.last = block[this.at++];
			this.played++;
			this.held--;
			if (this.at == block.length) {
				this.blocks.shift();
				this.at = 0;
			}
		}
		for (let c = 1; c < outputs[0].length; c++) outputs[0][c].set(out);
		if (dry || ++this.count % 3 == 0) this.worker.postMessage({ played: this.played, ran_dry: dry });
		return true;
	}
}
registerProcessor('speaker', Speaker);
