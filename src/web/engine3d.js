// The moving parts of an engine in 3D, with its own bore, stroke, rods, valve timing and layout. Lengths
// are metres. X goes along the crankshaft and Y up. Needs only WebGL2.
//
// A real engine turns many times between two pictures, so this has its own, slower crank. What glows
// in the cylinders is the pressure that the gas sums gave at the same degree of the crank.
const LAYOUTS = {
	// Banks are degrees from upright, and bank says which one each cylinder is in.
	subaru_impreza_wrx: { banks: [-90, 90], bank: i => i % 2 }, lancia_stratos: { banks: [32.5, -32.5], bank: i => +(i > 2), valves: 2 },
	red_bull_rb1: { banks: [45, -45], bank: i => +(i > 4) }, boss: { banks: [-45, 45], bank: i => i % 2 },
	volvo_240_turbo: { valves: 2 }, porsche_944: { valves: 2 }, jeep_willys: { valves: 2, side: true }, gunk: { valves: 2 },
};
function engine3d(canvas) {
	const gl = canvas.getContext('webgl2', { antialias: true, alpha: true, premultipliedAlpha: true });
	if (!gl) return null;
	const { sin, cos, PI, sqrt, abs, min, max } = Math, RAD = PI / 180;

	// --- Matrices, 16 numbers, column after column
	const mul = (a, b) => { const o = new Float32Array(16); for (let c = 0; c < 4; c++) for (let r = 0; r < 4; r++) o[c * 4 + r] = a[r] * b[c * 4] + a[4 + r] * b[c * 4 + 1] + a[8 + r] * b[c * 4 + 2] + a[12 + r] * b[c * 4 + 3]; return o; };
	const all = (...m) => m.reduce(mul);
	const move = (x, y, z) => new Float32Array([1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, y, z, 1]);
	const size = (x, y, z) => new Float32Array([x, 0, 0, 0, 0, y, 0, 0, 0, 0, z, 0, 0, 0, 0, 1]);
	const turnX = a => new Float32Array([1, 0, 0, 0, 0, cos(a), sin(a), 0, 0, -sin(a), cos(a), 0, 0, 0, 0, 1]);
	const turnY = a => new Float32Array([cos(a), 0, -sin(a), 0, 0, 1, 0, 0, sin(a), 0, cos(a), 0, 0, 0, 0, 1]);
	const turnZ = a => new Float32Array([cos(a), sin(a), 0, 0, -sin(a), cos(a), 0, 0, 0, 0, 1, 0, 0, 0, 0, 1]);

	// --- The shader: metal that mirrors a workshop with two long lamps
	const shader = (kind, text) => {
		const s = gl.createShader(kind);
		gl.shaderSource(s, '#version 300 es\nprecision highp float;\n' + text);
		gl.compileShader(s);
		if (!gl.getShaderParameter(s, gl.COMPILE_STATUS)) throw new Error(gl.getShaderInfoLog(s));
		return s;
	};
	const program = gl.createProgram();
	gl.attachShader(program, shader(gl.VERTEX_SHADER, `
layout(location=0) in vec3 at; layout(location=1) in vec3 normal;
uniform mat4 model, view; out vec3 n, p;
void main() { vec4 w = model * vec4(at, 1.); p = w.xyz; n = transpose(inverse(mat3(model))) * normal; gl_Position = view * w; }`));
	gl.attachShader(program, shader(gl.FRAGMENT_SHADER, `
in vec3 n, p; out vec4 result;
uniform vec3 eye, colour, glow; uniform float rough, metal, glass;
vec3 room(vec3 d, float r) {
	vec3 c = mix(vec3(.10, .055, .05), vec3(.42, .43, .46), smoothstep(-.5, .9, d.y));
	float wide = mix(.05, .55, r);
	float lamp = smoothstep(.20 + wide, .20 - wide * .3, abs(d.z - .35)) + .7 * smoothstep(.12 + wide, .12 - wide * .3, abs(d.z + .75));
	return c + lamp * smoothstep(-.1, .7, d.y) * mix(2.6, .75, r) * vec3(1., .97, .92);
}
void main() {
	vec3 v = normalize(eye - p), m = normalize(n);
	if (dot(m, v) < 0.) m = -m;
	float f = pow(1. - max(dot(m, v), 0.), 5.), lamp = max(dot(m, normalize(vec3(.35, .8, .5))), 0.);
	if (glass > 0.) {
		float rim = pow(1. - abs(dot(m, v)), 2.5);
		vec3 c = room(reflect(-v, m), .15) * (.15 + rim) + colour * .1 + glow;
		float a = clamp(glass + rim * .5 + max(glow.r, glow.b), 0., .92);
		result = vec4(pow(min(c, vec3(1.)), vec3(.4545)) * a, a);
		return;
	}
	vec3 base = mix(vec3(.04), colour, metal);
	vec3 c = room(reflect(-v, m), rough) * (base + (1. - base) * f * (1. - rough * .7));
	c += colour * (1. - metal * .75) * (lamp * .9 + .22) + glow;
	c = c / (1. + max(max(c.r, c.g), c.b) * .25);
	result = vec4(pow(min(c, vec3(1.)), vec3(.4545)), 1.);
}`));
	gl.linkProgram(program);
	if (!gl.getProgramParameter(program, gl.LINK_STATUS)) throw new Error(gl.getProgramInfoLog(program));
	const at = Object.fromEntries(['model', 'view', 'eye', 'colour', 'glow', 'rough', 'metal', 'glass'].map(n => [n, gl.getUniformLocation(program, n)]));

	// --- Shapes. Each is a list of corners with the way they face: x y z, nx ny nz.
	const tri = (o, a, b, c) => o.push(...a, ...b, ...c);
	// Turns an outline of [radius, height] around Y. Corners stay sharp.
	function lathe(line, parts = 36) {
		const o = [];
		for (let i = 0; i + 1 < line.length; i++) {
			const [r0, y0] = line[i], [r1, y1] = line[i + 1], long = Math.hypot(r1 - r0, y1 - y0) || 1, nr = (y1 - y0) / long, ny = -(r1 - r0) / long;
			for (let k = 0; k < parts; k++) {
				const v = (a, r, y) => [r * cos(a), y, r * sin(a), nr * cos(a), ny, nr * sin(a)];
				const a = 2 * PI * k / parts, b = 2 * PI * (k + 1) / parts;
				tri(o, v(a, r0, y0), v(a, r1, y1), v(b, r1, y1));
				tri(o, v(a, r0, y0), v(b, r1, y1), v(b, r0, y0));
			}
		}
		return o;
	}
	// A flat outline of [y, z] around a middle that sees all of it, with a thickness along X.
	function slab(line, thick) {
		const o = [], h = thick / 2, n = line.length;
		for (let i = 0; i < n; i++) {
			const [y0, z0] = line[i], [y1, z1] = line[(i + 1) % n], long = Math.hypot(y1 - y0, z1 - z0) || 1, ny = (z1 - z0) / long, nz = -(y1 - y0) / long;
			for (const s of [-1, 1]) tri(o, [s * h, 0, 0, s, 0, 0], [s * h, y0, z0, s, 0, 0], [s * h, y1, z1, s, 0, 0]);
			const a = [-h, y0, z0, 0, ny, nz], b = [h, y0, z0, 0, ny, nz], c = [h, y1, z1, 0, ny, nz], d = [-h, y1, z1, 0, ny, nz];
			tri(o, a, b, c); tri(o, a, c, d);
		}
		return o;
	}
	const put = (shape, m) => {
		const o = [];
		for (let i = 0; i < shape.length; i += 6) {
			const [x, y, z, a, b, c] = shape.slice(i, i + 6);
			o.push(m[0] * x + m[4] * y + m[8] * z + m[12], m[1] * x + m[5] * y + m[9] * z + m[13], m[2] * x + m[6] * y + m[10] * z + m[14], m[0] * a + m[4] * b + m[8] * c, m[1] * a + m[5] * b + m[9] * c, m[2] * a + m[6] * b + m[10] * c);
		}
		return o;
	};
	const rod = (r, long, parts) => lathe([[0, 0], [r, 0], [r, long], [0, long]], parts);
	const ring = (inner, outer, wide) => lathe([[inner, 0], [outer, 0], [outer, wide], [inner, wide], [inner, 0]], 30);
	// Along X instead of Y, with its middle at 0.
	const along = (shape, wide) => put(shape, all(turnZ(-PI / 2), move(0, -wide / 2, 0)));
	function spring(r, wire, turns) {
		const o = [], n = turns * 14, m = 6;
		const point = (i, k) => {
			const a = 2 * PI * i / 14, b = 2 * PI * k / m, out = [cos(a) * cos(b), sin(b), sin(a) * cos(b)];
			return [cos(a) * r + out[0] * wire, i / n, sin(a) * r + out[2] * wire, ...out];
		};
		for (let i = 0; i < n; i++) for (let k = 0; k < m; k++) { tri(o, point(i, k), point(i + 1, k), point(i + 1, k + 1)); tri(o, point(i, k), point(i + 1, k + 1), point(i, k + 1)); }
		return o;
	}
	let made = [];
	function mesh(shape, moves = false) {
		const box = gl.createVertexArray(), data = gl.createBuffer();
		gl.bindVertexArray(box);
		gl.bindBuffer(gl.ARRAY_BUFFER, data);
		gl.bufferData(gl.ARRAY_BUFFER, new Float32Array(shape), moves ? gl.DYNAMIC_DRAW : gl.STATIC_DRAW);
		for (const i of [0, 1]) { gl.enableVertexAttribArray(i); gl.vertexAttribPointer(i, 3, gl.FLOAT, false, 24, 12 * i); }
		const m = { box, data, count: shape.length / 6, write: corners => { gl.bindBuffer(gl.ARRAY_BUFFER, data); gl.bufferSubData(gl.ARRAY_BUFFER, 0, corners); } };
		made.push(m);
		return m;
	}

	const LOOKS = { // colour, roughness, metal
		steel: [[.56, .57, .6], .32, 1], forged: [[.36, .35, .35], .55, .9], alloy: [[.83, .84, .86], .38, 1], ringed: [[.12, .12, .13], .5, .8],
		inlet: [[.7, .74, .8], .22, 1], outlet: [[.55, .40, .28], .4, 1], coil: [[.16, .27, .5], .35, .6], cam: [[.62, .6, .58], .25, 1], iron: [[.2, .19, .19], .7, .7],
	};
	const lift = (deg, opens, closes) => {
		let since = (deg - opens) % 720;
		if (since < 0) since += 720;
		const long = closes - opens;
		return since < long ? sin(PI * since / long) ** 1.3 : 0;
	};

	let e = null, crank = 0, slow = 1 / 20;
	const trace = new Float32Array(180); // Pressure for every 4 degrees.
	function build(spec, name) {
		for (const m of made) { gl.deleteVertexArray(m.box); gl.deleteBuffer(m.data); }
		made = [];
		trace.fill(1e5);
		if (spec.block.rotors > 0) {
			e = rotary3d(spec.block, spec.valves, { mesh, part, all, move, size, turnX, slab, along, rod, ring, lathe, put, looks: LOOKS });
			return;
		}
		const b = spec.block, B = b.bore, S = b.stroke, R = S / 2, L = S * b.rod_ratio, plan = { banks: [0], bank: () => 0, valves: 4, ...LAYOUTS[name], ...(b.vee > 0 ? { banks: [-b.vee / 2, b.vee / 2], bank: i => i % 2 } : {}) };
		const count = b.fires.length, V = plan.banks.length > 1, wide = V ? B * .2 : B * .28, pitch = V ? B * 1.18 : B * 1.14, web = B * .11;
		const pinR = max(B * .24, R * .35), mainR = B * .29, head = B * .34, skirt = B * .3; // Of the piston, above and below its pin.
		const at = [];
		let now = 0;
		b.fires.forEach((c, i) => { at[c] = now; now += b.gaps?.length ? b.gaps[i] : 720 / count; });
		const places = [0, 0], deck = R + L + head + B * .012, open = B * .115;
		const cylinders = at.map((when, i) => {
			const bank = plan.bank(i), k = places[bank]++;
			return { at: when, bank, tilt: plan.banks[bank] * RAD, x: k * pitch + (V ? (bank ? 1 : -1) * (wide / 2 + web * .12) : 0) };
		});
		const middle = (max(...cylinders.map(c => c.x)) + min(...cylinders.map(c => c.x))) / 2;
		for (const c of cylinders) c.x -= middle;
		const first = min(...cylinders.map(c => c.x)) - pitch * .5, last = max(...cylinders.map(c => c.x)) + pitch * .5;
		// The web of the crank: round the pin, and a heavy fan on the other side.
		const cheek = [];
		for (let i = 0; i <= 16; i++) { const a = -PI / 2 + PI * i / 16; cheek.push([R + cos(a) * pinR * 1.2, sin(a) * pinR * 1.2]); }
		const heavy = min(R + pinR * 1.1, L - skirt - R * .2);
		for (let i = 0; i <= 18; i++) { const a = PI * .62 + PI * .76 * i / 18; cheek.push([cos(a) * heavy, sin(a) * heavy]); }
		const neck = pinR * .78, big = pinR * 1.38, small = B * .16, beam = B * .1;
		const conrod = [
			...along(ring(pinR * 1.02, big, wide * .82), wide * .82), ...put(along(ring(B * .11, small, wide * .8), wide * .8), move(0, L, 0)),
			...put(slab([[-(L * .5 - big * .8), -neck * .75], [L * .5 - small * .8, -beam], [L * .5 - small * .8, beam], [-(L * .5 - big * .8), neck * .75]].reverse(), wide * .3), move(0, L / 2 + (big - small) * .1, 0)),
		];
		for (const s of [-1, 1]) conrod.push(...put(slab([[-(L * .5 - big * .8), -B * .022], [L * .5 - small * .8, -B * .022], [L * .5 - small * .8, B * .022], [-(L * .5 - big * .8), B * .022]].reverse(), wide * .6), all(move(0, L / 2, 0), move(0, 0, s * (neck * .75 + beam) / 2), turnX(s * (neck * .75 - beam) / L * -1))));
		for (const s of [-1, 1]) conrod.push(...put(rod(B * .035, big * 1.5, 10), move(0, -big * .75, s * big * .98)));
		const r = B * .492, g = B * .018, line = [[0, head * .94], [r * .55, head * .94], [r * .62, head], [r, head]];
		const grooves = [];
		for (let i = 0; i < 3; i++) { const y = head - B * (.075 + .065 * i); line.push([r, y + g], [r * .95, y + g], [r * .95, y - g], [r, y - g]); grooves.push(...put(ring(r * .93, B * .4985, g * 1.7), move(0, y - g * .85, 0))); }
		line.push([r, -skirt * .1], [r * .985, -skirt], [r * .9, -skirt], [r * .88, head * .4], [0, head * .45]);
		// Two valves stand in line with the crank's sides, four in two pairs.
		const four = plan.valves == 4, valveR = { in: B * (four ? .178 : .235), out: B * (four ? .152 : .2) }, long = B * 1.02, stem = B * .03;
		const valve = rr => lathe([[0, 0], [rr, 0], [rr, B * .018], [rr * .82, B * .045], [rr * .4, B * .11], [stem, B * .24], [stem, long], [0, long]], 28);
		const cup = lathe([[0, long + B * .012], [B * .13, long + B * .012], [B * .13, long - B * .05], [B * .105, long - B * .05], [B * .105, long - B * .01], [0, long - B * .01]], 26);
		const base = B * .155, lobe = (opens, closes) => {
			const o = [];
			for (let i = 0; i < 72; i++) { const a = 2 * PI * i / 72, rr = base + open * lift(a / PI * 360, opens, closes); o.push([-cos(a) * rr, sin(a) * rr]); }
			return slab(o.reverse(), B * .16);
		};
		const v = spec.valves, m = { cheek: mesh(slab(cheek.reverse(), web)), pin: mesh(along(rod(pinR, wide + web, 28), wide + web)), main: mesh(along(rod(mainR, 1, 32), 1)),
			conrod: mesh(conrod), piston: mesh(lathe(line, 48)), grooves: mesh(grooves), wrist: mesh(along(ring(B * .06, B * .108, B * .8), B * .8)),
			liner: mesh(lathe([[B * .502, 0], [B * .502, 1]], 56)), rim: mesh(ring(B * .502, B * .545, B * .03)), gas: mesh(lathe([[0, 0], [B * .488, 0], [B * .488, 1], [0, 1]], 40)),
			in: mesh(valve(valveR.in)), out: mesh(valve(valveR.out)), cup: mesh(cup), spring: mesh(spring(B * .095, B * .013, 5)), shaft: mesh(along(rod(B * .1, 1, 24), 1)),
			lobeIn: mesh(lobe(v.intake_opens, v.intake_closes)), lobeOut: mesh(lobe(v.exhaust_opens, v.exhaust_closes)), gear: null, wheel: null };
		const wheelR = max(R + pinR * 1.6, B * 1.25), teeth = [];
		for (let i = 0; i < 180; i++) { const a = 2 * PI * i / 180, rr = wheelR * (i % 2 ? 1 : .975); teeth.push([cos(a) * rr, sin(a) * rr]); }
		const wheel = [...slab(teeth.slice().reverse(), B * .1), ...put(along(ring(wheelR * .55, wheelR * .9, B * .2), B * .2), move(B * .05, 0, 0))];
		for (let i = 0; i < 8; i++) wheel.push(...put(along(rod(B * .05, B * .16, 6), B * .16), all(turnX(PI * i / 4), move(B * .05, wheelR * .3, 0))));
		m.wheel = mesh(wheel);
		const pulley = [...along(lathe([[0, 0], [B * .62, 0], [B * .56, B * .07], [B * .62, B * .14], [B * .56, B * .21], [B * .62, B * .28], [0, B * .28]], 48), B * .28)];
		for (let i = 0; i < 3; i++) pulley.push(...put(along(rod(B * .07, B * .34, 6), B * .34), all(turnX(2 * PI * i / 3), move(0, B * .32, 0))));
		m.gear = mesh(pulley);
		const high = plan.side ? deck : deck + long + base * 2, reach = max(...plan.banks.map(a => abs(sin(a * RAD)))) * high, tall = max(...plan.banks.map(a => cos(a * RAD))) * high;
		e = { mid: (first + last) / 2 - B * .06, B, S, R, L, V, wide, web, mainR, pinR, head, deck, open, long, base, cylinders, first, last, m, v, plan, four, span: max(last - first + B * .9, 1.1 * (tall + wheelR), reach * 1.5 + B), up: (tall - wheelR) / 2, skirt, count };
	}

	// --- Drawing
	const eye = { turn: .55, tilt: .22, near: 1 };
	function part(m, model, look, glow = null, glass = 0) {
		const [colour, rough, metal] = look;
		gl.uniformMatrix4fv(at.model, false, model);
		gl.uniform3fv(at.colour, colour);
		gl.uniform3fv(at.glow, glow ?? [0, 0, 0]);
		gl.uniform1f(at.rough, rough);
		gl.uniform1f(at.metal, metal);
		gl.uniform1f(at.glass, glass);
		gl.bindVertexArray(m.box);
		gl.drawArrays(gl.TRIANGLES, 0, m.count);
	}
	function learn(look) {
		// Every picture shows some degrees of each cylinder. Together they make up a whole cycle.
		for (let i = 0; i < look[16]; i++) {
			const spot = Math.floor(look[22 + 5 * i] / 4) % 180;
			trace[spot] += (look[21 + 5 * i] - trace[spot]) * .5;
		}
	}
	const pressure = deg => { const p = deg / 4, i = Math.floor(p) % 180, s = p - Math.floor(p); return trace[i] * (1 - s) + trace[(i + 1) % 180] * s; };
	function frame(rpm, seconds) {
		if (!e) return;
		crank = (crank + rpm * 6 * (e.draw ? 2 / 3 : 1) * slow * min(seconds, .1)) % 720;
		const dense = min(devicePixelRatio || 1, 2), w = Math.round(canvas.clientWidth * dense), h = Math.round(canvas.clientHeight * dense);
		if (!w || !h) return;
		if (canvas.width != w || canvas.height != h) { canvas.width = w; canvas.height = h; }
		gl.viewport(0, 0, w, h);
		gl.clearColor(0, 0, 0, 0);
		gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT);
		gl.enable(gl.DEPTH_TEST);
		gl.disable(gl.BLEND);
		gl.useProgram(program);
		// Far enough to see all of it, in a tall picture as well as in a wide one.
		const zoom = 3.2, far = e.span * zoom * .62 * max(1, min(1.7, h / w)) / eye.near, f = zoom, a = w / h, n = far * .05, z = far * 4;
		const lens = new Float32Array([f / a * min(1, a) , 0, 0, 0, 0, f * min(1, a), 0, 0, 0, 0, (z + n) / (n - z), -1, 0, 0, 2 * z * n / (n - z), 0]);
		const from = [e.mid + far * cos(eye.tilt) * sin(eye.turn), far * sin(eye.tilt) + e.up, far * cos(eye.tilt) * cos(eye.turn)];
		gl.uniformMatrix4fv(at.view, false, all(lens, move(0, 0, -far), turnX(eye.tilt), turnY(-eye.turn), move(-e.mid, -e.up, 0)));
		gl.uniform3fv(at.eye, from);
		const soft = [];
		if (e.draw) e.draw(crank, pressure, soft);
		else pistons(soft);
		// See-through things last, from far to near.
		gl.enable(gl.BLEND);
		gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_ALPHA);
		gl.depthMask(false);
		const away = s => -((s.model[12] - from[0]) ** 2 + (s.model[13] - from[1]) ** 2 + (s.model[14] - from[2]) ** 2);
		for (const s of soft.sort((a, b) => away(a) - away(b))) part(s.m, s.model, s.look, s.glow, s.glass);
		gl.depthMask(true);
	}
	function pistons(soft) {
		const { m, B, R, L, deck } = e, X = LOOKS, half = (e.wide + e.web) / 2;
		const main = turnX(-crank * RAD);
		part(m.wheel, all(move(e.last + B * .12, 0, 0), main), X.steel);
		part(m.gear, all(move(e.first - B * .2, 0, 0), main), X.iron);
		e.cylinders.forEach((c, i) => {
			const deg = ((crank - c.at) % 720 + 720) % 720, t = deg * RAD;
			// All of this is upright, and then leans over with its bank.
			const bank = all(move(c.x, 0, 0), turnX(c.tilt)), y = R * cos(t), side = -R * sin(t), pin = y + sqrt(L * L - side * side);
			const throwAt = all(bank, turnX(-t));
			part(m.pin, all(throwAt, move(0, R, 0)), X.steel);
			for (const s of e.V ? [c.bank ? 1 : -1] : [-1, 1]) part(m.cheek, all(throwAt, move(s * half, 0, 0)), X.forged);
			part(m.conrod, all(bank, move(0, y, side), turnX(-Math.asin(side / L))), X.forged);
			const piston = all(bank, move(0, pin, 0));
			part(m.piston, piston, X.alloy);
			part(m.grooves, piston, X.ringed);
			part(m.wrist, all(piston), X.steel);
			const ins = lift(deg, e.v.intake_opens, e.v.intake_closes), outs = lift(deg, e.v.exhaust_opens, e.v.exhaust_closes);
			for (const [kind, sign, up] of [['in', 1, ins], ['out', -1, outs]]) {
				for (const x of e.four ? [-.2, .2] : [0]) {
					// Beside the cylinder they stand upside down and open upwards.
					const seat = e.plan.side ? all(bank, move((sign * .27) * B, deck + B * .02, B * .78), turnX(PI)) : all(bank, move(x * B, deck + B * .03, sign * B * (e.four ? .2 : .24)), turnX(sign * (e.four ? .3 : .42)));
					const v = all(seat, move(0, -up * e.open, 0));
					part(m[kind], v, kind == 'in' ? X.inlet : X.outlet);
					part(m.cup, v, X.steel);
					const low = B * .42, top = e.long - B * .03 - up * e.open;
					part(m.spring, all(seat, move(0, low, 0), size(1, top - low, 1)), X.coil);
					// The lobe touches the cup, so its middle is one small radius above the closed valve.
					const axis = all(seat, move(0, e.long + B * .012 + e.base, 0));
					part(m[kind == 'in' ? 'lobeIn' : 'lobeOut'], all(axis, turnX(-t / 2)), X.cam);
				}
			}
			// What is in the cylinder: blue for fresh air, orange while it burns, brown on its way out.
			const p = pressure(deg), hot = min(1, sqrt(max(0, p - 1.5e5) / 5e6)), burns = deg < 100 || deg > 700, roof = deck + B * .02, low = pin + e.head;
			const glow = burns ? [1.6 * hot, .62 * hot * hot + .1 * hot, .08 * hot] : ins > .02 ? [.02, .06, .16 * ins + .05] : outs > .02 ? [.16 * outs, .07 * outs, .04 * outs] : [.05 * hot, .05 * hot, .09 * hot];
			soft.push({ m: m.gas, model: all(bank, move(0, low, 0), size(1, max(roof - low, .0005), 1)), look: [[.5, .5, .5], .3, 0], glow, glass: .015 });
			const bottom = R + L - e.skirt - 2 * R + B * .08;
			soft.push({ m: m.liner, model: all(bank, move(0, bottom, 0), size(1, deck - bottom, 1)), look: [[.6, .7, .8], .1, 0], glow: null, glass: .03 });
			part(m.rim, all(bank, move(0, deck - B * .03, 0)), X.steel);
			part(m.rim, all(bank, move(0, bottom, 0)), X.steel);
		});
		// The bearings and the camshafts go all the way through.
		const long = e.last - e.first;
		for (let x = e.first; x <= e.last + .001; x += long / (e.V ? e.count / 2 : e.count)) part(m.main, all(move(x, 0, 0), main, size(B * .2, 1, 1)), X.steel);
		e.plan.banks.forEach((tilt, bank) => {
			const some = e.cylinders.find(c => c.bank == bank), deg = crank - some.at;
			for (const sign of [1, -1]) {
				const lean = turnX(tilt * RAD), seat = e.plan.side ? all(lean, move(0, deck + B * .02, B * .78), turnX(PI)) : all(lean, move(0, deck + B * .03, sign * B * (e.four ? .2 : .24)), turnX(sign * (e.four ? .3 : .42)));
				part(m.shaft, all(move((e.first + e.last) / 2, 0, 0), seat, move(0, e.long + B * .012 + e.base, 0), turnX(-deg * RAD / 2), size(long, 1, 1)), X.cam);
			}
		});
	}

	// --- Fingers: one turns it, two bring it nearer
	const fingers = new Map();
	const apart = () => { const [a, b] = [...fingers.values()]; return Math.hypot(a.x - b.x, a.y - b.y); };
	canvas.addEventListener('pointerdown', ev => { canvas.setPointerCapture(ev.pointerId); fingers.set(ev.pointerId, { x: ev.clientX, y: ev.clientY }); });
	canvas.addEventListener('pointermove', ev => {
		const was = fingers.get(ev.pointerId);
		if (!was) return;
		const before = fingers.size == 2 ? apart() : 0, dx = ev.clientX - was.x, dy = ev.clientY - was.y;
		was.x = ev.clientX; was.y = ev.clientY;
		if (fingers.size == 2) eye.near = min(4, max(.6, eye.near * apart() / (before || 1)));
		else { eye.turn -= dx * .008; eye.tilt = min(1.4, max(-.5, eye.tilt + dy * .008)); }
	});
	for (const end of ['pointerup', 'pointercancel', 'lostpointercapture']) canvas.addEventListener(end, ev => fingers.delete(ev.pointerId));
	canvas.addEventListener('wheel', ev => { ev.preventDefault(); eye.near = min(4, max(.6, eye.near * Math.exp(-ev.deltaY * .001))); }, { passive: false });
	return { build, frame, learn, eye, get crank() { return crank; }, set crank(v) { crank = v; }, set slow(v) { slow = v; } };
}
