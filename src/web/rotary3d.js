// The moving parts of a rotary, for engine3d.js, which gives it its shapes and its way to draw. X goes
// along the shaft from front to back and Y up, so the ports are at negative Z and the plugs at positive Z.
//
// The middle of a rotor goes round once with the shaft, and the rotor itself turns a third of that. So each
// of its tips draws the outline of the housing: y = e cos 3a + R cos a, and z the same with sines.
function rotary3d(block, valves, kit) {
	const { mesh, part, all, move, size, turnX, slab, along, rod, ring, lathe, put, looks: X } = kit;
	const { sin, cos, PI, min, max, sqrt, hypot } = Math, RAD = PI / 180;
	const count = block.rotors, R = block.rotor_radius, E = block.eccentricity, W = block.rotor_width;
	const iron = W * .625, end = W * .56, pitch = W + iron, middle = i => (i - (count - 1) / 2) * pitch;
	const first = middle(0) - W / 2 - end, last = middle(count - 1) + W / 2 + end;
	const wall = (a, more = 0) => {
		// `more` metres outside of it, straight away from the wall.
		const dy = -3 * E * sin(3 * a) - R * sin(a), dz = 3 * E * cos(3 * a) + R * cos(a), long = hypot(dy, dz);
		return [E * cos(3 * a) + R * cos(a) + more * dz / long, E * sin(3 * a) + R * sin(a) - more * dy / long];
	};
	// The side of a rotor is nearly a piece of a circle, which just misses the wall when the room is smallest.
	const flank = (share, less = 0) => {
		const a = (share - .5) * 120 * RAD, top = R - 2 * E - .0008, back = (R * R - top * top) / (2 * top - R);
		return sqrt((top + back) ** 2 - (back * sin(a)) ** 2) - back * cos(a) - less;
	};
	const N = 40, rotor = less => {
		const o = [];
		for (let k = 0; k < 3; k++) for (let i = 0; i < N; i++) { const a = (k * 120 + 120 * i / N) * RAD, r = flank(i / N, less); o.push([cos(a) * r, sin(a) * r]); }
		return o;
	};
	const tri = (o, ...corners) => { for (const c of corners) o.push(...c); };
	// Where one piece of an outline faces at one of its two corners: a bend is smooth and a corner stays sharp.
	const facing = (line, piece, corner) => {
		const n = line.length, way = i => { const p = line[i % n], q = line[(i + 1) % n], long = hypot(q[0] - p[0], q[1] - p[1]) || 1; return [(q[1] - p[1]) / long, (p[0] - q[0]) / long]; };
		const a = way(piece), b = way(piece == corner ? piece + n - 1 : piece + 1);
		if (a[0] * b[0] + a[1] * b[1] < .9) return a;
		const long = hypot(a[0] + b[0], a[1] + b[1]);
		return [(a[0] + b[0]) / long, (a[1] + b[1]) / long];
	};
	// A plate with a hole through it, along X. Both outlines are lists of [y, z] of the same length.
	const plate = (outer, inner, wide) => {
		const o = [], h = wide / 2, n = outer.length;
		for (let i = 0; i < n; i++) {
			const j = (i + 1) % n, [a, b, c, d] = [outer[i], outer[j], inner[j], inner[i]];
			for (const s of [-1, 1]) { const v = p => [s * h, ...p, s, 0, 0]; tri(o, v(a), v(b), v(c), v(a), v(c), v(d)); }
			for (const [line, way] of [[outer, 1], [inner, -1]]) {
				const p = line[i], q = line[j], np = facing(line, i, i), nq = facing(line, i, j);
				const v = (x, r, f) => [x, ...r, 0, way * f[0], way * f[1]];
				tri(o, v(-h, p, np), v(h, p, np), v(h, q, nq), v(-h, p, np), v(h, q, nq), v(-h, q, nq));
			}
		}
		return o;
	};
	const around = (n, f) => Array.from({ length: n }, (_, i) => f(2 * PI * i / n));
	const circle = (n, r) => around(n, a => [cos(a) * r, sin(a) * r]);

	// The rotor: a hollow triangle with a hub, and inside it a ring of teeth that rolls on a fixed gear. The
	// ring has three teeth for every two of the gear, which is what makes it turn at a third of the speed.
	const hub = R * .39, wide = W * .985, body = rotor(0), inner = rotor(R * .11);
	const same = (r) => body.map((_, i) => { const a = 2 * PI * i / body.length; return [cos(a) * r, sin(a) * r]; });
	const shell = [...plate(body, inner, wide), ...plate(inner, same(hub), wide * .3), ...plate(same(hub * 1.12), same(hub), wide * .62)];
	// Ribs from the hub to the tips.
	for (let k = 0; k < 3; k++) for (const s of [-.16, .16]) shell.push(...put(slab([[-R * .23, -R * .014], [R * .23, -R * .014], [R * .23, R * .014], [-R * .23, R * .014]], wide * .9), all(turnX((120 * k) * RAD), move(0, R * .66, s * R))));
	// The hollow in each side, where the mixture burns.
	const bowl = [];
	for (let k = 0; k < 3; k++) for (let i = -12; i < 12; i++) {
		const corner = (j, s) => { const a = (60 + 120 * k + 1.6 * j) * RAD, r = flank(.5 + 1.6 * j / 120, -.0004); return [s * W * .27 * sqrt(1 - (j / 12) ** 4), cos(a) * r, sin(a) * r, 0, cos(a), sin(a)]; };
		tri(bowl, corner(i, -1), corner(i, 1), corner(i + 1, 1), corner(i, -1), corner(i + 1, 1), corner(i + 1, -1));
	}
	const teeth = (n, r, deep) => { const o = []; for (let i = 0; i < n * 4; i++) { const a = 2 * PI * i / (n * 4); const q = r + (i % 4 < 2 ? deep : -deep); o.push([cos(a) * q, sin(a) * q]); } return o; };
	const seals = [];
	for (let k = 0; k < 3; k++) seals.push(...put(slab([[-.004, -.0015], [.004, -.0015], [.004, .0015], [-.004, .0015]].reverse(), W * .995), all(turnX(120 * k * RAD), move(0, R - .0035, 0))));
	// The line of the seals on the flat of the rotor.
	const line = plate(rotor(R * .035), rotor(R * .05), wide * 1.004);

	const wheelR = R * 1.32, rim = [];
	for (let i = 0; i < 180; i++) { const a = 2 * PI * i / 180, r = wheelR * (i % 2 ? 1 : .975); rim.push([cos(a) * r, sin(a) * r]); }
	const wheel = [...slab(rim.reverse(), W * .13), ...put(along(ring(wheelR * .55, wheelR * .9, W * .2), W * .2), move(W * .07, 0, 0))];
	for (let i = 0; i < 8; i++) wheel.push(...put(along(rod(W * .06, W * .2, 6), W * .2), all(turnX(PI * i / 4), move(W * .06, wheelR * .3, 0))));
	const b = W * .75, pulley = [...along(lathe([[0, 0], [b * .8, 0], [b * .74, b * .08], [b * .8, b * .16], [b * .74, b * .24], [b * .8, b * .32], [0, b * .32]], 48), b * .32)];
	const n = 120, inside = around(n, a => wall(a)), outside = around(n, a => wall(a, R * .2));
	// Of a housing only the edges are metal and the rest is glass, and the heavy irons between them are left
	// out, or they would hide the rotors.
	const m = {
		shell: mesh(shell), bowl: mesh(bowl), seals: mesh(seals), line: mesh(line), lobe: mesh(along(rod(hub * .98, W * .62, 48), W * .62)),
		main: mesh(along(rod(1, 1, 36), 1)), gear: mesh(plate(teeth(34, 2 * E - .0008, .0014), circle(136, 1.5 * E), W * .16)),
		track: mesh(plate(circle(204, 3 * E + .006), teeth(51, 3 * E + .0008, .0014), W * .16)),
		wheel: mesh(wheel), pulley: mesh(pulley), frame: mesh(plate(outside, inside, W * .05)), glass: mesh(plate(outside, inside, W)),
		plug: mesh(put([...rod(W * .055, R * .34, 16), ...put(rod(W * .1, R * .1, 6), move(0, R * .1, 0)), ...put(rod(W * .075, R * .2, 16), move(0, R * .2, 0))], turnX(PI / 2))),
		port: mesh(put(lathe([[W * .2, 0], [W * .2, R * .5], [W * .235, R * .5], [W * .235, 0], [W * .2, 0]], 32), turnX(-PI / 2))),
		window: mesh(along(rod(1, 1, 28), 1)),
	};
	// The gas in one room, which changes its shape all the time: a strip between a side and the wall.
	const STEPS = 28, rooms = Array.from({ length: 3 * count }, () => mesh(new Float32Array(STEPS * 24 * 6), true));
	const strip = new Float32Array(STEPS * 24 * 6);
	function fill(room, shaft, k) {
		const turn = shaft / 3 + 120 * k * RAD, cy = E * cos(shaft), cz = E * sin(shaft), h = W * .47;
		let at = 0;
		const push = (x, p, nx, ny, nz) => { strip[at++] = x; strip[at++] = p[0]; strip[at++] = p[1]; strip[at++] = nx; strip[at++] = ny; strip[at++] = nz; };
		const low = [], high = [];
		for (let i = 0; i <= STEPS; i++) {
			const share = min(max(i / STEPS, .004), .996), a = turn + 120 * share * RAD, r = flank(share);
			low.push([cy + cos(a) * r, cz + sin(a) * r]);
			high.push(wall(a, -.0004));
		}
		for (let i = 0; i < STEPS; i++) {
			const [a, b, c, d] = [low[i], low[i + 1], high[i + 1], high[i]];
			for (const s of [-1, 1]) { for (const p of [a, b, c, a, c, d]) push(s * h, p, s, 0, 0); }
			for (const [p, q] of [[d, c], [a, b]]) {
				const y = p[0], z = p[1], long = hypot(y, z) || 1;
				for (const [x, v] of [[-h, p], [h, p], [h, q], [-h, p], [h, q], [-h, q]]) push(x, v, 0, y / long, z / long);
			}
		}
		room.write(strip);
	}
	const at = [];
	let now = 0;
	block.fires.forEach((c, i) => { at[c] = now; now += block.gaps?.length ? block.gaps[i] : 720 / block.fires.length; });
	const open = (deg, from, until) => ((deg - from) % 720 + 720) % 720 < until - from;
	return {
		cycle: 720, mid: (first + last) / 2 - W * .05, up: 0, span: max(last - first + W * 1.4, 2.5 * (R + E)),
		// `crank` counts whole cycles of 720 degrees, in which the shaft turns three times.
		draw(crank, { bang, pressure, orange, brown }, soft) {
			const shaft = crank * 1.5 * RAD, spin = turnX(shaft), long = last - first;
			part(m.wheel, all(move(last + W * .16, 0, 0), spin), X.steel);
			part(m.pulley, all(move(first - W * .24, 0, 0), spin), X.iron);
			part(m.main, all(move((first + last) / 2, 0, 0), size(long + W * .5, E * 1.45, E * 1.45)), X.steel);
			for (let i = 0; i < count; i++) {
				// Of two rotors one is half a turn ahead of the other.
				const mine = crank - at[3 * i], turn = mine * 1.5 * RAD + PI / 2, x = middle(i);
				const centre = all(move(x, 0, 0), move(0, E * cos(turn), E * sin(turn))), body = all(centre, turnX(turn / 3));
				part(m.lobe, all(centre, turnX(turn)), X.steel);
				part(m.shell, body, X.forged);
				part(m.bowl, body, X.iron);
				part(m.line, body, X.steel);
				part(m.seals, body, X.ringed);
				part(m.track, all(body, move(-W * .42, 0, 0)), X.cam);
				part(m.gear, move(x - W * .42, 0, 0), X.steel);
				for (const s of [-1, 1]) part(m.frame, move(x + s * W * .475, 0, 0), X.alloy);
				soft.push({ m: m.glass, model: move(x, 0, 0), look: [[.6, .7, .8], .1, 0], glow: null, glass: .03 });
				// Two plugs one above the other, and across from them the ports: the intake is in the iron beside
				// the rotor, the exhaust in the housing below it.
				for (const y of [-.2, .2]) part(m.plug, move(x, y * R, wall(PI / 2)[1] - .001 + R * .02), X.alloy);
				part(m.port, all(move(x, ...wall(220 * RAD)), turnX(-.5)), X.outlet);
				part(m.window, all(move(x + W * .5, R * .42, -R * .62), turnX(.35), size(W * .02, R * .3, R * .17)), X.inlet);
				for (let k = 0; k < 3; k++) {
					// It fires when the middle of the first side is at the plugs, a quarter turn from the top.
					const deg = ((mine + 240 * k) % 720 + 720) % 720;
					fill(rooms[3 * i + k], turn, k);
					const good = bang(3 * i + k, deg), p = pressure(deg, good), hot = min(1, sqrt(max(0, p - 1.5e5) / 4e6)), burns = deg < 100 || deg > 700;
					const ins = open(deg, valves.intake_opens, valves.intake_closes), outs = open(deg, valves.exhaust_opens, valves.exhaust_closes);
					const glow = burns ? orange(hot, good) : ins ? [.02, .07, .22] : outs ? brown(1.2, good) : [.05 * hot + .01, .05 * hot + .02, .12 * hot + .05];
					soft.push({ m: rooms[3 * i + k], model: move(x, 0, 0), look: [[.5, .5, .5], .3, 0], glow, glass: .02 });
				}
			}
		},
	};
}
