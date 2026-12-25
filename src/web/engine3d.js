// The moving parts of an engine in 3D, with its own bore, stroke, rods, valve timing and layout. Lengths
// are metres. X goes along the crankshaft and Y up. Needs only WebGL2.
//
// A real engine turns many times between two pictures, so this has its own, slower crank. What glows
// in the cylinders is the pressure that the gas sums gave at the same degree of the crank. Whether a bang
// comes is what really happened to the last one of that cylinder, so misfires are as many as one hears.
//
// What is around them, and how the cylinders stand, comes from src/core/engine_body.cpp.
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
uniform mat4 model, view; out vec3 n, p, q;
void main() { q = at; vec4 w = model * vec4(at, 1.); p = w.xyz; n = transpose(inverse(mat3(model))) * normal; gl_Position = view * w; }`));
	gl.attachShader(program, shader(gl.FRAGMENT_SHADER, `
in vec3 n, p, q; out vec4 result;
uniform vec3 eye, colour, glow; uniform vec4 cut; uniform float rough, metal, glass, grain, worn, leaks;
vec3 dice(vec3 c) { c = fract(c * vec3(.1031, .103, .0973)); c += dot(c, c.yxz + 33.33); return fract((c.xxy + c.yxx) * c.zyx); }
vec3 speckle(vec3 spot) {
	vec3 c = floor(spot), k = smoothstep(0., 1., spot - c), sum = vec3(0.);
	for (int i = 0; i < 8; i++) { vec3 o = vec3(i & 1, i >> 1 & 1, i >> 2); vec3 w = mix(1. - k, k, o); sum += dice(c + o) * w.x * w.y * w.z; }
	return sum;
}
vec3 room(vec3 d, float r) {
	vec3 c = mix(vec3(.10, .055, .05), vec3(.42, .43, .46), smoothstep(-.5, .9, d.y));
	float wide = mix(.05, .55, r);
	float lamp = smoothstep(.20 + wide, .20 - wide * .3, abs(d.z - .35)) + .7 * smoothstep(.12 + wide, .12 - wide * .3, abs(d.z + .75));
	return c + lamp * smoothstep(-.1, .7, d.y) * mix(2.6, .75, r) * vec3(1., .97, .92);
}
void main() {
	// Cut open, everything on the near side of a plane is gone, and one sees the inside of the rest.
	float over = dot(cut.xyz, p) - cut.w;
	if (over > 0.) discard;
	vec3 v = normalize(eye - p), m = normalize(n), paint = colour;
	if (grain > 0.) {
		vec3 spot = p * 550.;
		float fine = clamp(1.4 - length(fwidth(spot)), 0., 1.) * grain;
		m = normalize(m + (speckle(spot) - .5) * fine * .55);
	}
	if (dot(m, v) < 0.) { m = -m; if (cut.xyz != vec3(0.)) paint *= .3; }
	if (cut.xyz != vec3(0.) && over > -.0022) paint = vec3(.95, .58, .03);
	float f = pow(1. - max(dot(m, v), 0.), 5.), lamp = max(dot(m, normalize(vec3(.35, .8, .5))), 0.);
	if (glass < 0.) { // Smoke, thick in the middle of a puff and gone at its edge.
		float a = -glass * pow(abs(dot(m, v)), 2.);
		result = vec4(pow(paint, vec3(.4545)) * a, a);
		return;
	}
	if (glass > 0.) {
		float rim = pow(1. - abs(dot(m, v)), 2.5);
		vec3 c = room(reflect(-v, m), .15) * (.15 + rim) + paint * .1 + glow;
		float a = clamp(glass + rim * .5 + max(glow.r, glow.b), 0., .92);
		result = vec4(pow(min(c, vec3(1.)), vec3(.4545)) * a, a);
		return;
	}
	float dull = rough, bare = metal;
	if (worn > 0.) { // The shine goes first.
		dull = mix(rough, max(rough, .62), worn);
		paint *= 1. - .3 * worn;
	}
	if (leaks > 0.) { // Oil that runs down the sides, dark and wet.
		float runs = speckle(vec3(q.x * 110., q.y * 6., q.z * 110.)).x * .7 + speckle(vec3(q.x * 260., q.y * 12., q.z * 260.) + 3.).y * .3;
		float line = mix(.86, .64, leaks), oil = smoothstep(line, line + .07, runs) * smoothstep(.25, .7, 1. - abs(normalize(n).y));
		paint = mix(paint, vec3(.03, .02, .012), oil * .8);
		dull = mix(dull, .14, oil);
		bare = mix(bare, .3, oil);
	}
	vec3 base = mix(vec3(.04), paint, bare);
	vec3 c = room(reflect(-v, m), dull) * (base + (1. - base) * f * (1. - dull * .7));
	c += paint * (1. - bare * .75) * (lamp * .9 + .22) + glow;
	c = c / (1. + max(max(c.r, c.g), c.b) * .25);
	result = vec4(pow(min(c, vec3(1.)), vec3(.4545)), 1.);
}`));
	gl.linkProgram(program);
	if (!gl.getProgramParameter(program, gl.LINK_STATUS)) throw new Error(gl.getProgramInfoLog(program));
	const at = Object.fromEntries(['model', 'view', 'eye', 'colour', 'glow', 'rough', 'metal', 'glass', 'grain', 'worn', 'leaks', 'cut'].map(n => [n, gl.getUniformLocation(program, n)]));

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
	const trace = new Float32Array(180); // Pressure for every 4 degrees, of bangs that didn't fail.
	// How well each cylinder burned last, and how well it burns on the screen. That one stays until its next bang.
	let real = [], shown = [];
	const health = { condition: 1, coolant: 90 };
	// Bangs that are weaker than the others rock the engine on its rubbers and hold up the crank.
	const shake = { lean: 0, speed: 0, lag: 0, usual: 1 };
	let puff = null, time = 0;
	function build(spec, body) {
		for (const m of made) { gl.deleteVertexArray(m.box); gl.deleteBuffer(m.data); }
		made = [];
		trace.fill(1e5);
		real = []; shown = [];
		puff = mesh(lathe(Array.from({ length: 13 }, (_, i) => [sin(PI * i / 12), -cos(PI * i / 12)]), 20));
		if (spec.block.rotors > 0) {
			e = rotary3d(spec.block, spec.valves, { mesh, part, all, move, size, turnX, slab, along, rod, ring, lathe, put, looks: LOOKS });
			dress(body);
			return;
		}
		const cycle = spec.block.two_stroke ? 360 : 720, b = spec.block, B = b.bore, S = b.stroke, R = S / 2, L = S * b.rod_ratio, plan = body.layout;
		const count = b.fires.length, V = plan.banks.length > 1, wide = V && !plan.star ? B * .2 : B * .28, pitch = B * plan.pitch, web = B * .11;
		const pinR = max(B * .24, R * .35), mainR = B * .29, head = B * .34, skirt = B * .3; // Of the piston, above and below its pin.
		const at = [];
		let now = 0;
		b.fires.forEach((c, i) => { at[c] = now; now += b.gaps?.length ? b.gaps[i] : cycle / count; });
		const deck = R + L + head + B * .012, open = B * .115;
		// Each leans with its bank, and in some engines a little to its own side.
		const cylinders = at.map((when, i) => ({ at: when, bank: plan.bank[i], tilt: (plan.banks[plan.bank[i]] + plan.lean[i]) * RAD, x: plan.x[i] * B }));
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
			for (let i = 0; i < 72; i++) { const a = 2 * PI * i / 72, rr = base + open * lift(a / PI * cycle / 2, opens, closes); o.push([-cos(a) * rr, sin(a) * rr]); }
			return slab(o.reverse(), B * .16);
		};
		const v = spec.valves, m = { cheek: mesh(slab(cheek.reverse(), web)), pin: mesh(along(rod(pinR, wide + web, 28), wide + web)), main: mesh(along(rod(mainR, 1, 32), 1)),
			conrod: mesh(conrod), piston: mesh(lathe(line, 48)), grooves: mesh(grooves), wrist: mesh(along(ring(B * .06, B * .108, B * .8), B * .8)),
			liner: mesh(lathe([[B * .502, 0], [B * .502, 1]], 56)), rim: mesh(ring(B * .502, B * .545, B * .03)), gas: mesh(lathe([[0, 0], [B * .488, 0], [B * .488, 1], [0, 1]], 40)),
			in: mesh(valve(valveR.in)), out: mesh(valve(valveR.out)), cup: mesh(cup), spring: mesh(spring(B * .095, B * .013, 5)), shaft: mesh(along(rod(B * .1, 1, 24), 1)),
			lobeIn: mesh(plan.all_out ? lobe(v.exhaust_opens, v.exhaust_closes) : lobe(v.intake_opens, v.intake_closes)), lobeOut: mesh(lobe(v.exhaust_opens, v.exhaust_closes)), gear: null, wheel: null };
		const wheelR = max(R + pinR * 1.6, B * 1.25), teeth = [];
		for (let i = 0; i < 180; i++) { const a = 2 * PI * i / 180, rr = wheelR * (i % 2 ? 1 : .975); teeth.push([cos(a) * rr, sin(a) * rr]); }
		const wheel = [...slab(teeth.slice().reverse(), B * .1), ...put(along(ring(wheelR * .55, wheelR * .9, B * .2), B * .2), move(B * .05, 0, 0))];
		for (let i = 0; i < 8; i++) wheel.push(...put(along(rod(B * .05, B * .16, 6), B * .16), all(turnX(PI * i / 4), move(B * .05, wheelR * .3, 0))));
		m.wheel = mesh(wheel);
		const pulley = [...along(lathe([[0, 0], [B * .62, 0], [B * .56, B * .07], [B * .62, B * .14], [B * .56, B * .21], [B * .62, B * .28], [0, B * .28]], 48), B * .28)];
		for (let i = 0; i < 3; i++) pulley.push(...put(along(rod(B * .07, B * .34, 6), B * .34), all(turnX(2 * PI * i / 3), move(0, B * .32, 0))));
		m.gear = mesh(pulley);
		const high = !plan.valves ? deck + B * .7 : plan.side ? deck : deck + long + base * 2, reach = max(...plan.banks.map(a => abs(sin(a * RAD)))) * high, tall = max(...plan.banks.map(a => cos(a * RAD))) * high;
		e = { cycle, mid: (first + last) / 2 - B * .06, B, S, R, L, V, wide, web, mainR, pinR, head, deck, open, long, base, cylinders, first, last, m, v, plan, four, span: max(last - first + B * .9, 1.1 * (tall + wheelR), reach * 1.5 + B), up: (tall - wheelR) / 2, skirt, count, sizes: body };
		if (plan.star) { e.span = 2.1 * high; e.up = 0; }
		// Where the valves of one side stand, before the bank leans. In a V the intake is on the inside.
		e.seat = (bank, sign) => {
			const s = (V && !plan.star ? plan.banks[bank] > 0 : plan.mirrored) ? -sign : sign;
			return plan.single ? move(0, deck + B * .03, 0) : all(move(0, deck + B * .03, s * B * (four ? .2 : .24)), turnX(s * (four ? .3 : .42)));
		};
		dress(body);
	}
	// Another engine is first seen from its best side. The same one with other parts stays as it is.
	function show(spec, body) {
		if (known != spec.name + body.turn) { eye.turn = body.turn; eye.tilt = .42; eye.near = 1; }
		known = spec.name + body.turn; // One's own can become another kind.
		build(spec, body);
	}

	// What is around the moving parts. One long list of corners, and which of them have which paint.
	let around = null;
	function dress(body) {
		if (!body.parts.length) { around = null; return; }
		const m = mesh(body.corners);
		// The eight corners of its box say how far away one has to be.
		const middle = [0, 1, 2].map(i => (body.low[i] + body.high[i]) / 2), wide = [0, 1, 2].map(i => body.high[i] - body.low[i]);
		around = { m, body, middle, span: Math.hypot(...wide) * .76 };
	}
	function drawn(how) {
		if (!around || how == 'inside') return;
		gl.bindVertexArray(around.m.box);
		gl.uniform3fv(at.glow, [0, 0, 0]);
		gl.uniform1f(at.glass, 0);
		let open = null; // What turns is never cut.
		if (how == 'cut') {
			const { cut, cut_top } = around.body, side = !cut_top && cos(eye.turn) < 0 ? -1 : 1;
			open = [...cut.map(v => v * side), 0];
		}
		for (const p of around.body.parts) {
			gl.uniformMatrix4fv(at.model, false, p.turns ? all(move(0, p.y, p.z), turnX(-crank * p.turns * RAD)) : move(0, p.y, p.z));
			gl.uniform4fv(at.cut, open && !p.turns ? open : [0, 0, 0, 1]);
			gl.uniform3fv(at.colour, p.colour);
			gl.uniform1f(at.rough, p.rough);
			gl.uniform1f(at.metal, p.metal);
			gl.uniform1f(at.grain, p.grain);
			gl.uniform1f(at.leaks, p.turns ? 0 : max(0, .8 - health.condition) / .8);
			gl.drawArrays(gl.TRIANGLES, p.first, p.count);
		}
		gl.uniform1f(at.grain, 0);
		gl.uniform1f(at.leaks, 0);
		gl.uniform4f(at.cut, 0, 0, 0, 1);
	}

	// --- Drawing
	let known = null; // The engine that one looks at.
	const eye = { turn: .55, tilt: .42, near: 1, how: 'whole' }; // How: whole, cut (open) or inside (only the moving parts).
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
			real[i] = look[look.length - look[16] + i];
			const deg = look[22 + 5 * i], spot = Math.floor(deg / 4) % 180;
			if (real[i] < .5 && deg < (e?.cycle ?? 720) / 2) continue;
			trace[spot] += (look[21 + 5 * i] - trace[spot]) * .5;
		}
	}
	const usual = deg => { const p = deg / 4, i = Math.floor(p) % 180, s = p - Math.floor(p); return trace[i] * (1 - s) + trace[(i + 1) % 180] * s; };
	// Without a bang the gas only gets its room back, so the way down is like the way up.
	const pressure = (deg, bang) => {
		if (deg >= e.cycle / 2) return usual(deg);
		const squeezed = usual(e.cycle - .01 - deg) * .93;
		return max(squeezed + (usual(deg) - squeezed) * bang, 5e4);
	};
	// How well a cylinder burns at this place of its cycle. Just before the top it hears of its next bang.
	function bang(i, deg) {
		const since = (deg + 24) % e.cycle, was = shown[i];
		if (was && since >= was.since) { was.since = since; return was.bang; }
		const now = min(real[i] ?? 1, 1.3);
		shown[i] = { since, bang: now };
		if (was) {
			const less = (shake.usual - now) * min(1, sqrt(4 / max(1, real.length)));
			shake.speed += less * .42;
			shake.lag = min(.5, max(-.5, shake.lag + less * .3));
			shake.usual += (now - shake.usual) * .12;
		}
		return now;
	}
	// What one sees of the gas: blue for fresh air, orange while it burns, brown on its way out. A charge that
	// didn't burn stays blue all the way. A worn engine burns dull and red, and its oil makes the rest grey.
	const orange = (hot, burns) => { const dull = 1 - (1 - health.condition) * .45, k = min(1, burns), c = 1 - k; return [1.6 * hot * k * dull + .02 * c, (.62 * hot * hot * dull + .1 * hot) * k * dull + .07 * c, .08 * hot * k + (.1 + .16 * hot) * c]; };
	const brown = (much, burns) => { const k = min(1, burns), c = 1 - k, oil = 1 - health.condition; return [(.16 * k + .02 * c + .16 * oil) * much, (.07 + .24 * oil) * much, (.04 * k + .2 * c + .28 * oil) * much]; };
	function frame(rpm, seconds) {
		if (!e) return;
		seconds = min(seconds, .1);
		crank = (crank + rpm * 6 * (e.draw ? 2 / 3 : 1) * slow * (1 - shake.lag) * seconds) % 720;
		time += seconds;
		// A spring that swings three times a second. In small steps, because a slow phone draws only a few pictures.
		for (let i = 0; i < 8; i++) { shake.speed -= (shake.lean * 355 + shake.speed * 7) * seconds / 8; shake.lean += shake.speed * seconds / 8; }
		shake.lean = min(.05, max(-.05, shake.lean));
		shake.lag *= Math.exp(-5 * seconds);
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
		const zoom = 3.2, how = around ? eye.how : 'inside', dressed = how != 'inside';
		const [midX, midY, midZ] = dressed ? around.middle : [e.mid, e.up, 0], far = (dressed ? around.span : e.span) * zoom * .62 * max(1, min(1.7, h / w)) / eye.near, f = zoom, a = w / h, n = far * .05, z = far * 4;
		const lens = new Float32Array([f / a * min(1, a) , 0, 0, 0, 0, f * min(1, a), 0, 0, 0, 0, (z + n) / (n - z), -1, 0, 0, 2 * z * n / (n - z), 0]);
		const from = [midX + far * cos(eye.tilt) * sin(eye.turn), far * sin(eye.tilt) + midY, midZ + far * cos(eye.tilt) * cos(eye.turn)];
		gl.uniformMatrix4fv(at.view, false, all(lens, move(0, 0, -far), turnX(eye.tilt), turnY(-eye.turn), move(-midX, -midY, -midZ), turnX(shake.lean)));
		gl.uniform3fv(at.eye, from);
		gl.uniform4f(at.cut, 0, 0, 0, 1);
		gl.uniform1f(at.worn, 1 - health.condition);
		drawn(how);
		const soft = [];
		if (e.draw) e.draw(crank, { bang, pressure, orange, brown }, soft);
		else pistons(soft, how);
		smoke(soft, rpm, dressed);
		// See-through things last, from far to near.
		gl.enable(gl.BLEND);
		gl.blendFunc(gl.ONE, gl.ONE_MINUS_SRC_ALPHA);
		gl.depthMask(false);
		const away = s => -((s.model[12] - from[0]) ** 2 + (s.model[13] - from[1]) ** 2 + (s.model[14] - from[2]) ** 2);
		for (const s of soft.sort((a, b) => away(a) - away(b))) part(s.m, s.model, s.look, s.glow, s.glass);
		gl.depthMask(true);
	}
	// Oil that burns makes blue smoke, and water that boils makes white steam.
	function smoke(soft, rpm, dressed) {
		const oil = min(1, max(0, .7 - health.condition) / .6) * min(1, rpm / 600), steam = min(1, max(0, health.coolant - 112) / 14), much = max(oil, steam);
		if (much < .02) return;
		const [x, y, z] = dressed ? around.middle : [e.mid, e.up, 0], span = dressed ? around.span : e.span, top = dressed ? around.body.high[1] - span * .08 : y + span * .2;
		const long = dressed ? around.body.high[0] - around.body.low[0] : span * .7, white = steam / (oil + steam);
		for (let i = 0; i < 18; i++) {
			const age = (time * .28 + i * .618) % 1, from = i % 3 - 1, r = span * (.025 + .085 * age);
			soft.push({ m: puff, model: all(move(x + long * .28 * from + sin(i * 5 + time * .7) * span * .04 * age, top + span * .42 * age, z + cos(i * 3 + time * .5) * span * .05 * age), size(r, r, r)),
				look: [[.2 + .55 * white, .23 + .53 * white, .29 + .49 * white], 1, 0], glow: null, glass: -much * .5 * min(1, age * 7) * (1 - age) });
		}
	}
	function pistons(soft, how) {
		const { m, B, R, L, deck } = e, X = LOOKS, half = (e.wide + e.web) / 2, dressed = how != 'inside';
		const main = turnX(-crank * RAD);
		const { pulley, wheel } = e.sizes;
		part(m.wheel, all(move(e.last + B * .12, 0, 0), main, size(1, wheel, wheel)), X.steel);
		part(m.gear, all(move(dressed ? around.body.pulley_x : e.first - B * .2, 0, 0), main, size(1, pulley, pulley)), X.iron);
		const degrees = c => ((crank - c.at) % e.cycle + e.cycle) % e.cycle;
		if (how == 'whole') { e.cylinders.forEach((c, i) => bang(i, degrees(c))); return; } // It still shakes.
		e.cylinders.forEach((c, i) => {
			const deg = degrees(c), t = deg * RAD;
			// All of this is upright, and then leans over with its bank.
			const bank = all(move(c.x, 0, 0), turnX(c.tilt)), above = all(move(c.x, 0, 0), turnX(e.plan.banks[c.bank] * RAD)), y = R * cos(t), side = -R * sin(t), pin = y + sqrt(L * L - side * side);
			const throwAt = all(bank, turnX(-t));
			part(m.pin, all(throwAt, move(0, R, 0)), X.steel);
			for (const s of e.V && !e.plan.star ? [c.bank ? 1 : -1] : [-1, 1]) part(m.cheek, all(throwAt, move(s * half, 0, 0)), X.forged);
			part(m.conrod, all(bank, move(0, y, side), turnX(-Math.asin(side / L))), X.forged);
			const piston = all(bank, move(0, pin, 0));
			part(m.piston, piston, X.alloy);
			part(m.grooves, piston, X.ringed);
			part(m.wrist, all(piston), X.steel);
			const ins = lift(deg, e.v.intake_opens, e.v.intake_closes), outs = lift(deg, e.v.exhaust_opens, e.v.exhaust_closes);
			for (const [kind, sign, up] of !e.plan.valves ? [] : [['in', 1, e.plan.all_out ? outs : ins], ['out', -1, outs]]) {
				for (const x of e.four ? [-.2, .2] : [e.plan.single ? sign * .25 : 0]) {
					// Beside the cylinder they stand upside down and open upwards.
					const seat = e.plan.side ? all(above, move((sign * .27) * B, deck + B * .02, B * .78), turnX(PI)) : all(above, move(x * B, 0, 0), e.seat(c.bank, sign));
					const v = all(seat, move(0, -up * e.open, 0));
					part(m[kind], v, kind == 'in' && !e.plan.all_out ? X.inlet : X.outlet);
					part(m.cup, v, X.steel);
					const low = B * .42, top = e.long - B * .03 - up * e.open;
					part(m.spring, all(seat, move(0, low, 0), size(1, top - low, 1)), X.coil);
					// The lobe touches the cup, so its middle is one small radius above the closed valve.
					const axis = all(seat, move(0, e.long + B * .012 + e.base, 0));
					part(m[kind == 'in' ? 'lobeIn' : 'lobeOut'], all(axis, turnX(-t * 360 / e.cycle)), X.cam);
				}
			}
			const good = bang(i, deg), p = pressure(deg, good), hot = min(1, sqrt(max(0, p - 1.5e5) / 5e6)), burns = deg < 100 || deg > e.cycle - 20, roof = deck + B * .02, low = pin + e.head;
			const glow = burns ? orange(hot, good) : ins > .02 ? [.02, .06, .16 * ins + .05] : outs > .02 ? brown(outs, good) : [.05 * hot, .05 * hot, .09 * hot];
			soft.push({ m: m.gas, model: all(bank, move(0, low, 0), size(1, max(roof - low, .0005), 1)), look: [[.5, .5, .5], .3, 0], glow, glass: .015 });
			const bottom = R + L - e.skirt - 2 * R + B * .08;
			soft.push({ m: m.liner, model: all(bank, move(0, bottom, 0), size(1, deck - bottom, 1)), look: [[.6, .7, .8], .1, 0], glow: null, glass: .03 });
			part(m.rim, all(bank, move(0, deck - B * .03, 0)), X.steel);
			part(m.rim, all(bank, move(0, bottom, 0)), X.steel);
		});
		// The bearings and the camshafts go all the way through.
		const long = e.last - e.first;
		for (let x = e.first; x <= e.last + .001; x += long / (e.plan.star ? 2 - e.count % 2 : e.V ? e.count / 2 : e.count)) part(m.main, all(move(x, 0, 0), main, size(B * .2, 1, 1)), X.steel);
		e.plan.banks.forEach((tilt, bank) => {
			const some = e.cylinders.find(c => c.bank == bank), deg = crank - some.at;
			for (const sign of !e.plan.valves ? [] : e.plan.single || e.plan.side ? [1] : [1, -1]) {
				const lean = turnX(tilt * RAD), seat = e.plan.side ? all(lean, move(0, deck + B * .02, B * .78), turnX(PI)) : all(lean, e.seat(bank, sign));
				part(m.shaft, all(move(e.plan.star ? some.x : (e.first + e.last) / 2, 0, 0), seat, move(0, e.long + B * .012 + e.base, 0), turnX(-deg * RAD * 360 / e.cycle), size(e.plan.star ? B * .7 : long, 1, 1)), X.cam);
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
	return { build: show, frame, learn, eye, health, shake, get crank() { return crank; }, set crank(v) { crank = v; }, set slow(v) { slow = v; } };
}
