#include "engine_view.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include <SDL.h>
#include <SDL_opengl.h>
#include <SDL_opengl_glext.h>

#include "rotary_view.hpp"

namespace ngen {

namespace {

#define NGEN_GL(DO) \
	DO(PFNGLCREATESHADERPROC, glCreateShader) DO(PFNGLSHADERSOURCEPROC, glShaderSource) DO(PFNGLCOMPILESHADERPROC, glCompileShader) \
	DO(PFNGLGETSHADERIVPROC, glGetShaderiv) DO(PFNGLGETSHADERINFOLOGPROC, glGetShaderInfoLog) DO(PFNGLCREATEPROGRAMPROC, glCreateProgram) \
	DO(PFNGLATTACHSHADERPROC, glAttachShader) DO(PFNGLLINKPROGRAMPROC, glLinkProgram) DO(PFNGLGETPROGRAMIVPROC, glGetProgramiv) \
	DO(PFNGLDELETESHADERPROC, glDeleteShader) DO(PFNGLUSEPROGRAMPROC, glUseProgram) DO(PFNGLGETUNIFORMLOCATIONPROC, glGetUniformLocation) \
	DO(PFNGLUNIFORMMATRIX4FVPROC, glUniformMatrix4fv) DO(PFNGLUNIFORM3FVPROC, glUniform3fv) DO(PFNGLUNIFORM3FPROC, glUniform3f) DO(PFNGLUNIFORM1FPROC, glUniform1f) DO(PFNGLUNIFORM4FPROC, glUniform4f) \
	DO(PFNGLGENVERTEXARRAYSPROC, glGenVertexArrays) DO(PFNGLBINDVERTEXARRAYPROC, glBindVertexArray) DO(PFNGLDELETEVERTEXARRAYSPROC, glDeleteVertexArrays) \
	DO(PFNGLGENBUFFERSPROC, glGenBuffers) DO(PFNGLBINDBUFFERPROC, glBindBuffer) DO(PFNGLBUFFERDATAPROC, glBufferData) \
	DO(PFNGLDELETEBUFFERSPROC, glDeleteBuffers) DO(PFNGLENABLEVERTEXATTRIBARRAYPROC, glEnableVertexAttribArray) \
	DO(PFNGLVERTEXATTRIBPOINTERPROC, glVertexAttribPointer)
struct GL {
#define DO(TYPE, NAME) TYPE NAME = nullptr;
	NGEN_GL(DO)
#undef DO
	bool load() {
		bool fine = true;
#define DO(TYPE, NAME) fine = (NAME = reinterpret_cast<TYPE>(SDL_GL_GetProcAddress(#NAME))) && fine;
		NGEN_GL(DO)
#undef DO
		return fine;
	}
} gl;

float lift(float deg, float opens, float closes) {
	float since = fmodf(deg - opens, 720);
	if (since < 0)
		since += 720;
	const float open = closes - opens;
	return since < open ? powf(std::max(sinf(PI * since / open), 0.0f), 1.3f) : 0;
}


const char *VERTEX = R"(#version 330 core
layout(location=0) in vec3 at; layout(location=1) in vec3 normal;
uniform mat4 model, view; out vec3 n, p, q;
void main() { q = at; vec4 w = model * vec4(at, 1.); p = w.xyz; n = transpose(inverse(mat3(model))) * normal; gl_Position = view * w; })";

// Metal that mirrors a workshop with two long lamps.
const char *PIXEL = R"(#version 330 core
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
	float lamp = (1. - smoothstep(.20 - wide * .3, .20 + wide, abs(d.z - .35))) + .7 * (1. - smoothstep(.12 - wide * .3, .12 + wide, abs(d.z + .75)));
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
	float f = pow(1. - clamp(dot(m, v), 0., 1.), 5.), lamp = max(dot(m, normalize(vec3(.35, .8, .5))), 0.);
	if (glass < 0.) { // Smoke, thick in the middle of a puff and gone at its edge.
		float a = -glass * pow(abs(dot(m, v)), 2.);
		result = vec4(pow(paint, vec3(.4545)) * a, a);
		return;
	}
	if (glass > 0.) {
		float rim = pow(1. - min(abs(dot(m, v)), 1.), 2.5);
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
})";

struct Mesh {
	GLuint box = 0, data = 0;
	GLsizei count = 0;
};
struct Cylinder {
	float at = 0, tilt = 0, x = 0; // Tilt with its own lean, beside that of its bank.
	int bank = 0;
};

} // namespace

struct EngineView::Parts {
	GLuint program = 0;
	GLint model = 0, view = 0, eye = 0, colour = 0, glow = 0, rough = 0, metal = 0, glass = 0, grain = 0, worn = 0, leaks = 0, cut = 0;
	std::vector<Mesh> made;
	Mesh cheek, pin, main, conrod, piston, grooves, wrist, liner, rim, gas, in, out, cup, coil, shaft, lobe_in, lobe_out, pulley, wheel, puff;
	EngineLayout plan;
	EngineBody body; // Its corners are only in the meshes.
	std::vector<Mesh> around;
	ValveSpec valves;
	std::vector<Cylinder> cylinders;
	float B = 0, R = 0, L = 0, wide = 0, web = 0, head = 0, skirt = 0, deck = 0, open = 0, tall = 0, base = 0, first = 0, last = 0, span = 1, up = 0, mid = 0;
	bool vee = false;
	float cycle = 720; // Degrees of the crank from one bang of a cylinder to its next.
	// Instead of all cylinders, for an engine with rotors.
	std::unique_ptr<RotaryView> rotary;
	std::vector<Mesh> rotary_meshes;

	Mesh mesh(const Shape &shape) {
		Mesh m;
		gl.glGenVertexArrays(1, &m.box);
		gl.glGenBuffers(1, &m.data);
		gl.glBindVertexArray(m.box);
		gl.glBindBuffer(GL_ARRAY_BUFFER, m.data);
		gl.glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(shape.size() * sizeof(Corner)), shape.data(), GL_STATIC_DRAW);
		for (GLuint i : { 0u, 1u }) {
			gl.glEnableVertexAttribArray(i);
			gl.glVertexAttribPointer(i, 3, GL_FLOAT, GL_FALSE, sizeof(Corner), reinterpret_cast<const void *>(size_t(12 * i)));
		}
		gl.glBindVertexArray(0);
		m.count = GLsizei(shape.size());
		made.push_back(m);
		return m;
	}
	void clear() {
		for (Mesh &m : made) {
			gl.glDeleteVertexArrays(1, &m.box);
			gl.glDeleteBuffers(1, &m.data);
		}
		made.clear();
	}
	void part(const Mesh &m, const M4 &where, const Look &look, V3 shine = {}, float clear_ = 0) const {
		gl.glUniformMatrix4fv(model, 1, GL_FALSE, where.v);
		gl.glUniform3fv(colour, 1, &look.colour.x);
		gl.glUniform3fv(glow, 1, &shine.x);
		gl.glUniform1f(rough, look.rough);
		gl.glUniform1f(metal, look.metal);
		gl.glUniform1f(glass, clear_);
		gl.glBindVertexArray(m.box);
		glDrawArrays(GL_TRIANGLES, 0, m.count);
	}
	// Where a valve sits, with its stem along Y.
	M4 seat(const M4 &bank, size_t which, float x, int sign) const {
		if (plan.side) // Beside the cylinder they stand upside down and open upwards.
			return bank * move(x, deck + B * .02f, B * .78f) * turn_x(PI);
		if (plan.single)
			return bank * move(x, deck + B * .03f, 0);
		const float s = float(sign) * plan.intake_side(which);
		return bank * move(x, deck + B * .03f, s * B * (four() ? .2f : .24f)) * turn_x(s * (four() ? .3f : .42f));
	}
	bool four() const { return plan.valves == 4; }
	// What is around the moving parts, whole or without the half that is towards the eye.
	void draw_body(float crank, float yaw, bool open, float condition) const {
		gl.glUniform1f(glass, 0);
		gl.glUniform3f(glow, 0, 0, 0);
		const float side = !body.cut_top && cosf(yaw) < 0 ? -1.0f : 1.0f;
		for (size_t i = 0; i < around.size(); i++) {
			const BodyPart &p = body.parts[i];
			const bool whole = !open || p.turns != 0; // What turns is never cut.
			whole ? gl.glUniform4f(cut, 0, 0, 0, 1) : gl.glUniform4f(cut, body.cut[0] * side, body.cut[1] * side, body.cut[2] * side, 0);
			gl.glUniform1f(grain, p.grain);
			gl.glUniform1f(leaks, p.turns != 0 ? 0 : std::max(0.0f, .8f - condition) / .8f);
			part(around[i], move(0, p.y, p.z) * turn_x(-crank * p.turns * RAD), { { p.colour[0], p.colour[1], p.colour[2] }, p.rough, p.metal });
		}
		gl.glUniform1f(grain, 0);
		gl.glUniform1f(leaks, 0);
		gl.glUniform4f(cut, 0, 0, 0, 1);
	}
};

EngineView::EngineView() : it(std::make_unique<Parts>()) {}
EngineView::~EngineView() = default; // What it made goes away with the context.

bool EngineView::start() {
	if (!gl.load())
		return false;
	const GLuint program = gl.glCreateProgram();
	for (auto [kind, text] : { std::pair<GLenum, const char *>{ GL_VERTEX_SHADER, VERTEX }, { GL_FRAGMENT_SHADER, PIXEL } }) {
		const GLuint shader = gl.glCreateShader(kind);
		GLint fine = 0;
		gl.glShaderSource(shader, 1, &text, nullptr);
		gl.glCompileShader(shader);
		gl.glGetShaderiv(shader, GL_COMPILE_STATUS, &fine);
		if (!fine) {
			char why[1024] = "";
			gl.glGetShaderInfoLog(shader, sizeof why, nullptr, why);
			fprintf(stderr, "ngen_studio: %s\n", why);
			return false;
		}
		gl.glAttachShader(program, shader);
		gl.glDeleteShader(shader);
	}
	GLint fine = 0;
	gl.glLinkProgram(program);
	gl.glGetProgramiv(program, GL_LINK_STATUS, &fine);
	if (!fine)
		return false;
	auto place = [&](const char *name) { return gl.glGetUniformLocation(program, name); };
	it->program = program;
	it->model = place("model"), it->view = place("view"), it->eye = place("eye"), it->colour = place("colour");
	it->glow = place("glow"), it->rough = place("rough"), it->metal = place("metal"), it->glass = place("glass"), it->grain = place("grain"), it->worn = place("worn"), it->leaks = place("leaks"), it->cut = place("cut");
	return true;
}

void EngineView::build(const EngineSpec &spec) {
	Parts &e = *it;
	if (!e.program)
		return;
	e.clear();
	trace.fill(1e5f);
	heard.fill(false);
	bangs.fill({});
	Line round;
	for (int i = 0; i <= 12; i++)
		round.push_back({ sinf(PI * float(i) / 12), -cosf(PI * float(i) / 12) });
	e.puff = e.mesh(lathe(round, 20));
	e.body = make_body(spec);
	e.plan = e.body.layout;
	e.around.clear();
	for (BodyPart &p : e.body.parts) {
		Shape shape;
		shape.reserve(p.corners.size() / 6);
		for (size_t i = 0; i < p.corners.size(); i += 6)
			shape.push_back({ { p.corners[i], p.corners[i + 1], p.corners[i + 2] }, { p.corners[i + 3], p.corners[i + 4], p.corners[i + 5] } });
		e.around.push_back(e.mesh(shape));
		p.corners = {};
	}
	e.valves = spec.valves;
	e.cycle = float(spec.cycle());
	e.rotary.reset();
	e.rotary_meshes.clear();
	e.cylinders.clear();
	if (spec.block.rotors > 0) {
		e.rotary = std::make_unique<RotaryView>(spec);
		for (const Shape &shape : e.rotary->shapes)
			e.rotary_meshes.push_back(e.mesh(shape));
		e.span = e.rotary->span, e.mid = e.rotary->mid, e.up = 0;
		return;
	}
	const float B = e.B = float(spec.block.bore), R = e.R = float(spec.block.stroke) / 2, L = e.L = float(spec.block.stroke * spec.block.rod_ratio);
	const int count = spec.cylinders();
	e.vee = e.plan.banks.size() > 1;
	const float wide = e.wide = B * (e.vee && !e.plan.star ? .2f : .28f), pitch = B * e.plan.pitch, web = e.web = B * .11f;
	const float pin_r = std::max(B * .24f, R * .35f), main_r = B * .29f, head = e.head = B * .34f, skirt = e.skirt = B * .3f;
	const float deck = e.deck = R + L + head + B * .012f, open = e.open = B * .115f;
	(void)deck;
	e.cylinders.assign(size_t(count), {});
	float now = 0;
	for (int i = 0; i < count; i++) {
		e.cylinders[size_t(spec.block.fires[size_t(i)])].at = now;
		now += spec.block.gaps.empty() ? e.cycle / count : float(spec.block.gaps[size_t(i)]);
	}
	float low = 1e9f, high = -1e9f;
	for (int i = 0; i < count; i++) {
		Cylinder &c = e.cylinders[size_t(i)];
		c.bank = e.plan.bank[size_t(i)];
		c.tilt = (e.plan.banks[size_t(c.bank)] + e.plan.lean[size_t(i)]) * RAD;
		c.x = e.plan.x[size_t(i)] * B;
		low = std::min(low, c.x), high = std::max(high, c.x);
	}
	e.first = (low - high) / 2 - pitch * .5f, e.last = (high - low) / 2 + pitch * .5f;

	// The web of the crank: round the pin, and a heavy fan on the other side.
	Line cheek;
	for (int i = 0; i <= 16; i++) {
		const float a = -PI / 2 + PI * i / 16;
		cheek.push_back({ R + cosf(a) * pin_r * 1.2f, sinf(a) * pin_r * 1.2f });
	}
	const float heavy = std::min(R + pin_r * 1.1f, L - skirt - R * .2f);
	for (int i = 0; i <= 18; i++) {
		const float a = PI * .62f + PI * .76f * i / 18;
		cheek.push_back({ cosf(a) * heavy, sinf(a) * heavy });
	}
	const float neck = pin_r * .78f, big = pin_r * 1.38f, small = B * .16f, beam = B * .1f;
	auto blade = [&](float at_big, float at_small) {
		return Line{ { -(L * .5f - big * .8f), at_big }, { L * .5f - small * .8f, at_small }, { L * .5f - small * .8f, -at_small }, { -(L * .5f - big * .8f), -at_big } };
	};
	Shape conrod = along(ring(pin_r * 1.02f, big, wide * .82f), wide * .82f);
	add(conrod, put(along(ring(B * .11f, small, wide * .8f), wide * .8f), move(0, L, 0)));
	add(conrod, put(slab(blade(neck * .75f, beam), wide * .3f), move(0, L / 2 + (big - small) * .1f, 0)));
	for (float s : { -1.0f, 1.0f }) {
		add(conrod, put(slab(blade(B * .022f, B * .022f), wide * .6f), move(0, L / 2, s * (neck * .75f + beam) / 2) * turn_x(-s * (neck * .75f - beam) / L)));
		add(conrod, put(rod(B * .035f, big * 1.5f, 10), move(0, -big * .75f, s * big * .98f)));
	}
	const float r = B * .492f, g = B * .018f;
	Line crown{ { 0, head * .94f }, { r * .55f, head * .94f }, { r * .62f, head }, { r, head } };
	Shape grooves;
	for (int i = 0; i < 3; i++) {
		const float y = head - B * (.075f + .065f * i);
		crown.insert(crown.end(), { { r, y + g }, { r * .95f, y + g }, { r * .95f, y - g }, { r, y - g } });
		add(grooves, put(ring(r * .93f, B * .4985f, g * 1.7f), move(0, y - g * .85f, 0)));
	}
	crown.insert(crown.end(), { { r, -skirt * .1f }, { r * .985f, -skirt }, { r * .9f, -skirt }, { r * .88f, head * .4f }, { 0, head * .45f } });
	const float tall = e.tall = B * 1.02f, stem = B * .03f, base = e.base = B * .155f;
	auto valve = [&](float rr) {
		return lathe({ { 0, 0 }, { rr, 0 }, { rr, B * .018f }, { rr * .82f, B * .045f }, { rr * .4f, B * .11f }, { stem, B * .24f }, { stem, tall }, { 0, tall } }, 28);
	};
	auto lobe = [&](double opens, double closes) {
		Line o;
		for (int i = 71; i >= 0; i--) {
			const float a = 2 * PI * i / 72, rr = base + open * lift(a / PI * e.cycle / 2, float(opens), float(closes));
			o.push_back({ -cosf(a) * rr, sinf(a) * rr });
		}
		return slab(o, B * .16f);
	};
	e.cheek = e.mesh(slab(cheek, web));
	e.pin = e.mesh(along(rod(pin_r, wide + web, 28), wide + web));
	e.main = e.mesh(along(rod(main_r, 1, 32), 1));
	e.conrod = e.mesh(conrod);
	e.piston = e.mesh(lathe(crown, 48));
	e.grooves = e.mesh(grooves);
	e.wrist = e.mesh(along(ring(B * .06f, B * .108f, B * .8f), B * .8f));
	e.liner = e.mesh(lathe({ { B * .502f, 0 }, { B * .502f, 1 } }, 56));
	e.rim = e.mesh(ring(B * .502f, B * .545f, B * .03f));
	e.gas = e.mesh(lathe({ { 0, 0 }, { B * .488f, 0 }, { B * .488f, 1 }, { 0, 1 } }, 40));
	e.in = e.mesh(valve(B * (e.four() ? .178f : .235f)));
	e.out = e.mesh(valve(B * (e.four() ? .152f : .2f)));
	e.cup = e.mesh(lathe({ { 0, tall + B * .012f }, { B * .13f, tall + B * .012f }, { B * .13f, tall - B * .05f }, { B * .105f, tall - B * .05f }, { B * .105f, tall - B * .01f }, { 0, tall - B * .01f } }, 26));
	e.coil = e.mesh(spring(B * .095f, B * .013f, 5));
	e.shaft = e.mesh(along(rod(B * .1f, 1, 24), 1));
	e.lobe_in = e.mesh(e.plan.all_out ? lobe(spec.valves.exhaust_opens, spec.valves.exhaust_closes) : lobe(spec.valves.intake_opens, spec.valves.intake_closes));
	e.lobe_out = e.mesh(lobe(spec.valves.exhaust_opens, spec.valves.exhaust_closes));
	const float wheel_r = std::max(R + pin_r * 1.6f, B * 1.25f);
	Line teeth;
	for (int i = 0; i < 180; i++) {
		const float a = 2 * PI * i / 180, rr = wheel_r * (i % 2 ? 1 : .975f);
		teeth.push_back({ cosf(a) * rr, sinf(a) * rr });
	}
	Shape wheel = slab(teeth, B * .1f);
	add(wheel, put(along(ring(wheel_r * .55f, wheel_r * .9f, B * .2f), B * .2f), move(B * .05f, 0, 0)));
	for (int i = 0; i < 8; i++)
		add(wheel, put(along(rod(B * .05f, B * .16f, 6), B * .16f), turn_x(PI * i / 4) * move(B * .05f, wheel_r * .3f, 0)));
	e.wheel = e.mesh(wheel);
	Shape pulley = along(lathe({ { 0, 0 }, { B * .62f, 0 }, { B * .56f, B * .07f }, { B * .62f, B * .14f }, { B * .56f, B * .21f }, { B * .62f, B * .28f }, { 0, B * .28f } }, 48), B * .28f);
	for (int i = 0; i < 3; i++)
		add(pulley, put(along(rod(B * .07f, B * .34f, 6), B * .34f), turn_x(2 * PI * i / 3) * move(0, B * .32f, 0)));
	e.pulley = e.mesh(pulley);

	const float reach = e.plan.side || !e.plan.valves ? deck + (e.plan.valves ? 0 : B * .7f) : deck + tall + base * 2;
	float sideways = 0, upwards = 0;
	for (float bank : e.plan.banks)
		sideways = std::max(sideways, fabsf(sinf(bank * RAD)) * reach), upwards = std::max(upwards, cosf(bank * RAD) * reach);
	e.span = std::max({ e.last - e.first + B * .9f, 1.1f * (upwards + wheel_r), sideways * 1.5f + B });
	e.up = (upwards - wheel_r) / 2;
	if (e.plan.star)
		e.span = 2.1f * reach, e.up = 0;
	e.mid = (e.first + e.last) / 2 - B * .06f;
}

double EngineView::best_turn() const { return it->body.turn; }

void EngineView::learn(const esim_cyl_telemetry_t *cylinders, unsigned count) {
	bang_count = std::min(count, unsigned(bangs.size()));
	for (unsigned i = 0; i < bang_count; i++) {
		bangs[i].real = cylinders[i].bang;
		if (cylinders[i].bang < .5f && cylinders[i].crank_deg < it->cycle / 2)
			continue;
		const size_t at = size_t(std::max(cylinders[i].crank_deg, 0.0f) / 4) % 180;
		trace[at] += (cylinders[i].pressure_pa - trace[at]) * (heard[at] ? .3f : 1.0f);
		heard[at] = true;
	}
	fill_gaps();
}

void EngineView::fill_gaps() {
	const auto first = std::find(heard.begin(), heard.end(), true);
	if (first == heard.end())
		return;
	const int start = int(first - heard.begin());
	for (int i = 0, last = start; i < 180;) {
		int next = last + 1;
		while (!heard[size_t(next % 180)])
			next++;
		for (int k = last + 1; k < next; k++) {
			const float share = float(k - last) / float(next - last);
			trace[size_t(k % 180)] = trace[size_t(last % 180)] * (1 - share) + trace[size_t(next % 180)] * share;
		}
		i += next - last;
		last = next;
	}
}

// How well a cylinder burns at this place of its cycle. Just before the top it hears of its next bang.
float EngineView::bang(size_t cylinder, float deg) {
	Bang &b = bangs[cylinder % bangs.size()];
	const float since = fmodf(deg + 24, it->cycle), was = b.since;
	b.since = since;
	if (since >= was && was >= 0)
		return b.shown;
	b.shown = std::min(b.real, 1.3f);
	if (was >= 0) {
		const float less = (usual - b.shown) * std::min(1.0f, sqrtf(4.0f / float(std::max(bang_count, 1u))));
		lean_speed += less * .42f;
		lag = std::clamp(lag + less * .3f, -.5f, .5f);
		usual += (b.shown - usual) * .12f;
	}
	return b.shown;
}

float EngineView::pressure(float deg, float bang) const {
	const auto common = [&](float at) {
		const float spot = at / 4, part = spot - floorf(spot);
		return trace[size_t(spot) % 180] * (1 - part) + trace[(size_t(spot) + 1) % 180] * part;
	};
	if (deg >= it->cycle / 2)
		return common(deg);
	// Without a bang the gas only gets its room back, so the way down is like the way up.
	const float squeezed = common(it->cycle - .01f - deg) * .93f;
	return std::max(squeezed + (common(deg) - squeezed) * bang, 5e4f);
}

// What one sees of the gas: blue for fresh air, orange while it burns, brown on its way out. A charge that didn't
// burn stays blue all the way. A worn engine burns dull and red, and its oil makes the rest grey.
V3 EngineView::orange(float hot, float burns) const {
	const float dull = 1 - (1 - float(condition)) * .45f, k = std::min(1.0f, burns), c = 1 - k;
	return { 1.6f * hot * k * dull + .02f * c, (.62f * hot * hot * dull + .1f * hot) * k * dull + .07f * c, .08f * hot * k + (.1f + .16f * hot) * c };
}
V3 EngineView::brown(float much, float burns) const {
	const float k = std::min(1.0f, burns), c = 1 - k, oil = 1 - float(condition);
	return { (.16f * k + .02f * c + .16f * oil) * much, (.07f + .24f * oil) * much, (.04f * k + .2f * c + .28f * oil) * much };
}

void EngineView::draw(int x, int y, int width, int height, double rpm, double seconds) {
	const Parts &e = *it;
	if (!e.program || (e.cylinders.empty() && !e.rotary) || width < 8 || height < 8)
		return;
	seconds = std::min(seconds, .1);
	crank = fmod(crank + rpm * 6 * (e.rotary ? 2.0 / 3 : 1.0) / slower * (1 - lag) * seconds, 720);
	time += seconds;
	// A spring that swings three times a second. In small steps, for when the pictures come slowly.
	for (int i = 0; i < 8; i++) {
		lean_speed -= (lean * 355 + lean_speed * 7) * float(seconds) / 8;
		lean += lean_speed * float(seconds) / 8;
	}
	lean = std::clamp(lean, -.05f, .05f);
	lag *= expf(-5 * float(seconds));
	glViewport(x, y, width, height);
	glEnable(GL_SCISSOR_TEST);
	glScissor(x, y, width, height);
	glEnable(GL_DEPTH_TEST);
	glDepthMask(GL_TRUE);
	glClear(GL_DEPTH_BUFFER_BIT);
	glDisable(GL_BLEND);
	glDisable(GL_CULL_FACE);
	gl.glUseProgram(e.program);
	const bool dressed = !e.around.empty() && shown != Inside;
	const std::array<float, 3> &lo = e.body.low, &hi = e.body.high;
	const float around = hypotf(hypotf(hi[0] - lo[0], hi[1] - lo[1]), hi[2] - lo[2]) * .84f;
	const V3 middle = dressed ? V3{ (lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, (lo[2] + hi[2]) / 2 } : V3{ e.mid, e.up, 0 };
	// Far enough to see all of it, in a tall picture as well as in a wide one.
	const float zoom = 3.2f, a = float(width) / height, distance = (dressed ? around : e.span) * zoom * .5f * std::clamp(1 / a, 1.0f, 1.7f) / float(zoom_in), f = zoom * std::min(1.0f, a), n = distance * .05f, z = distance * 4;
	const M4 lens{ { f / a, 0, 0, 0, 0, f, 0, 0, 0, 0, (z + n) / (n - z), -1, 0, 0, 2 * z * n / (n - z), 0 } };
	const float yaw = float(turn), pitch = float(tilt);
	const V3 from{ middle.x + distance * cosf(pitch) * sinf(yaw), distance * sinf(pitch) + middle.y, middle.z + distance * cosf(pitch) * cosf(yaw) };
	gl.glUniformMatrix4fv(e.view, 1, GL_FALSE, (lens * move(0, 0, -distance) * turn_x(pitch) * turn_y(-yaw) * move(-middle.x, -middle.y, -middle.z) * turn_x(lean)).v);
	gl.glUniform3fv(e.eye, 1, &from.x);
	gl.glUniform1f(e.grain, 0);
	gl.glUniform1f(e.leaks, 0);
	gl.glUniform1f(e.worn, 1 - float(condition));
	gl.glUniform4f(e.cut, 0, 0, 0, 1);
	if (dressed)
		e.draw_body(float(crank), yaw, shown == Cut, float(condition));

	const float B = e.B, R = e.R, L = e.L, deck = e.deck, half = (e.wide + e.web) / 2;
	struct Soft {
		const Mesh *mesh;
		M4 where;
		Look look;
		V3 glow;
		float glass;
	};
	std::vector<Soft> soft;
	if (e.rotary) {
		const RotaryView::Gas gas{ [&](int room, float deg) { return bang(size_t(room), deg); }, [&](float deg, float good) { return pressure(deg, good); },
			[&](float hot, float good) { return orange(hot, good); }, [&](float much, float good) { return brown(much, good); } };
		for (const RotaryView::Drawn &d : e.rotary->draw(crank, gas)) {
			const Mesh &mesh = e.rotary_meshes[d.shape];
			if (d.moved) {
				gl.glBindBuffer(GL_ARRAY_BUFFER, mesh.data);
				gl.glBufferData(GL_ARRAY_BUFFER, GLsizeiptr(e.rotary->shapes[d.shape].size() * sizeof(Corner)), e.rotary->shapes[d.shape].data(), GL_STREAM_DRAW);
			}
			if (d.glass > 0)
				soft.push_back({ &mesh, d.where, d.look, d.glow, d.glass });
			else
				e.part(mesh, d.where, d.look, d.glow);
		}
	}
	const M4 main = turn_x(-float(crank) * RAD);
	if (!e.rotary) {
	e.part(e.wheel, move(e.last + B * .12f, 0, 0) * main * size(1, e.body.wheel, e.body.wheel), STEEL);
	e.part(e.pulley, move(dressed ? e.body.pulley_x : e.first - B * .2f, 0, 0) * main * size(1, e.body.pulley, e.body.pulley), IRON);
	const bool inside = shown != Whole || !dressed;
	for (size_t i = 0; i < e.cylinders.size(); i++) {
		const Cylinder &c = e.cylinders[i];
		const float deg = fmodf(float(crank) - c.at + 720, e.cycle), t = deg * RAD, good = bang(i, deg);
		if (!inside)
			continue; // It still shakes.
		// All of this is upright, and then leans over with its bank.
		const M4 bank = move(c.x, 0, 0) * turn_x(c.tilt), throws = bank * turn_x(-t), above = move(c.x, 0, 0) * turn_x(e.plan.banks[size_t(c.bank)] * RAD);
		const float up = R * cosf(t), side = -R * sinf(t), pin = up + sqrtf(L * L - side * side);
		e.part(e.pin, throws * move(0, R, 0), STEEL);
		for (float s : { -1.0f, 1.0f })
			if (!e.vee || e.plan.star || s == (c.bank ? 1 : -1))
				e.part(e.cheek, throws * move(s * half, 0, 0), FORGED);
		e.part(e.conrod, bank * move(0, up, side) * turn_x(-asinf(side / L)), FORGED);
		const M4 piston = bank * move(0, pin, 0);
		e.part(e.piston, piston, ALLOY);
		e.part(e.grooves, piston, RINGED);
		e.part(e.wrist, piston, STEEL);
		const float ins = lift(deg, float(e.valves.intake_opens), float(e.valves.intake_closes)), outs = lift(deg, float(e.valves.exhaust_opens), float(e.valves.exhaust_closes));
		for (int sign : { 1, -1 }) {
			if (!e.plan.valves)
				break;
			const float opened = (sign > 0 && !e.plan.all_out ? ins : outs) * e.open;
			for (int k = 0; k < (e.four() ? 2 : 1); k++) {
				const M4 seat = e.seat(above, size_t(c.bank), (e.plan.side ? sign * .27f : e.plan.single ? sign * .25f : e.four() ? (k ? .2f : -.2f) : 0) * B, sign), valve = seat * move(0, -opened, 0);
				e.part(sign > 0 ? e.in : e.out, valve, sign > 0 && !e.plan.all_out ? INLET : OUTLET);
				e.part(e.cup, valve, STEEL);
				const float low = B * .42f, top = e.tall - B * .03f - opened;
				e.part(e.coil, seat * move(0, low, 0) * size(1, top - low, 1), COIL);
				// The lobe touches the cup, so its middle is one small radius above the closed valve.
				e.part(sign > 0 ? e.lobe_in : e.lobe_out, seat * move(0, e.tall + B * .012f + e.base, 0) * turn_x(-t * 360 / e.cycle), CAM);
			}
		}
		const float p = pressure(deg, good), hot = std::min(1.0f, sqrtf(std::max(0.0f, p - 1.5e5f) / 5e6f)), roof = deck + B * .02f, low = pin + e.head;
		const V3 glow = deg < 100 || deg > e.cycle - 20 ? orange(hot, good)
			: ins > .02f ? V3{ .02f, .06f, .16f * ins + .05f } : outs > .02f ? brown(outs, good) : V3{ .05f * hot, .05f * hot, .09f * hot };
		soft.push_back({ &e.gas, bank * move(0, low, 0) * size(1, std::max(roof - low, .0005f), 1), GAS, glow, .015f });
		const float bottom = L - R - e.skirt + B * .08f;
		soft.push_back({ &e.liner, bank * move(0, bottom, 0) * size(1, deck - bottom, 1), GLASS, {}, .03f });
		e.part(e.rim, bank * move(0, deck - B * .03f, 0), STEEL);
		e.part(e.rim, bank * move(0, bottom, 0), STEEL);
	}
	// The bearings and the camshafts go all the way through.
	const float length = e.last - e.first;
	const int bearings = e.plan.star ? 2 - int(e.cylinders.size() % 2) : int(e.cylinders.size()) / (e.vee ? 2 : 1);
	for (int i = 0; inside && i <= bearings; i++)
		e.part(e.main, move(e.first + length * i / bearings, 0, 0) * main * size(B * .2f, 1, 1), STEEL);
	const auto along_shaft = [&](size_t b) { return e.plan.star ? e.cylinders[b].x : 0.0f; };
	for (size_t b = 0; inside && e.plan.valves && b < e.plan.banks.size(); b++)
		for (int sign : { 1, -1 })
			if (sign > 0 || !(e.plan.single || e.plan.side))
				e.part(e.shaft, e.seat(turn_x(e.plan.banks[b] * RAD), b, along_shaft(b), sign) * move(0, e.tall + B * .012f + e.base, 0) * turn_x(-float(crank) * RAD * 360 / e.cycle) * size(e.plan.star ? B * .7f : length, 1, 1), CAM);

	}

	// Oil that burns makes blue smoke, and water that boils makes white steam.
	const float oil = std::clamp((.7f - float(condition)) / .6f, 0.0f, 1.0f) * std::min(1.0f, float(rpm) / 600), steam = std::clamp((float(coolant_c) - 112) / 14, 0.0f, 1.0f), much = std::max(oil, steam);
	if (much > .02f) {
		const float around_it = dressed ? around * .9f : e.span, top = dressed ? hi[1] - around_it * .08f : middle.y + around_it * .2f, wide = dressed ? hi[0] - lo[0] : e.span * .7f, white = steam / (oil + steam);
		for (int i = 0; i < 18; i++) {
			const float t = float(time), age = float(fmod(time * .28 + i * .618, 1)), r = around_it * (.025f + .085f * age);
			soft.push_back({ &e.puff, move(middle.x + wide * .28f * float(i % 3 - 1) + sinf(float(i) * 5 + t * .7f) * around_it * .04f * age, top + around_it * .42f * age, middle.z + cosf(float(i) * 3 + t * .5f) * around_it * .05f * age) * size(r, r, r),
				{ { .2f + .55f * white, .23f + .53f * white, .29f + .49f * white }, 1, 0 }, {}, -much * .5f * std::min(1.0f, age * 7) * (1 - age) });
		}
	}

	// See-through things last, from far to near.
	glEnable(GL_BLEND);
	glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	glDepthMask(GL_FALSE);
	auto away = [&](const Soft &s) { return hypotf(hypotf(s.where.v[12] - from.x, s.where.v[13] - from.y), s.where.v[14] - from.z); };
	std::sort(soft.begin(), soft.end(), [&](const Soft &p, const Soft &q) { return away(p) > away(q); });
	for (const Soft &s : soft)
		e.part(*s.mesh, s.where, s.look, s.glow, s.glass);
	glDepthMask(GL_TRUE);
	gl.glBindVertexArray(0);
	gl.glUseProgram(0);
	glDisable(GL_DEPTH_TEST);
	glDisable(GL_SCISSOR_TEST);
}

} // namespace ngen
