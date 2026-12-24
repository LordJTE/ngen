#include "engine_view.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>

#include <SDL.h>
#include <SDL_opengl.h>
#include <SDL_opengl_glext.h>

namespace ngen {

namespace {

constexpr float PI = 3.14159265358979f, RAD = PI / 180;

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

struct V3 {
	float x = 0, y = 0, z = 0;
};

// 16 numbers, column after column.
struct M4 {
	float v[16];
	M4 operator*(const M4 &b) const {
		M4 o;
		for (int c = 0; c < 4; c++)
			for (int r = 0; r < 4; r++)
				o.v[c * 4 + r] = v[r] * b.v[c * 4] + v[4 + r] * b.v[c * 4 + 1] + v[8 + r] * b.v[c * 4 + 2] + v[12 + r] * b.v[c * 4 + 3];
		return o;
	}
};
M4 move(float x, float y, float z) { return { { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, y, z, 1 } }; }
M4 size(float x, float y, float z) { return { { x, 0, 0, 0, 0, y, 0, 0, 0, 0, z, 0, 0, 0, 0, 1 } }; }
M4 turn_x(float a) { return { { 1, 0, 0, 0, 0, cosf(a), sinf(a), 0, 0, -sinf(a), cosf(a), 0, 0, 0, 0, 1 } }; }
M4 turn_y(float a) { return { { cosf(a), 0, -sinf(a), 0, 0, 1, 0, 0, sinf(a), 0, cosf(a), 0, 0, 0, 0, 1 } }; }
M4 turn_z(float a) { return { { cosf(a), sinf(a), 0, 0, -sinf(a), cosf(a), 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 } }; }

// --- Shapes: corners with the way they face
struct Corner {
	V3 at, faces;
};
using Shape = std::vector<Corner>;
using Line = std::vector<std::array<float, 2>>;

void tri(Shape &o, const Corner &a, const Corner &b, const Corner &c) { o.insert(o.end(), { a, b, c }); }
void add(Shape &o, const Shape &more) { o.insert(o.end(), more.begin(), more.end()); }

// Turns an outline of radius and height around Y. Corners stay sharp.
Shape lathe(const Line &line, int parts = 36) {
	Shape o;
	for (size_t i = 0; i + 1 < line.size(); i++) {
		const float r0 = line[i][0], y0 = line[i][1], r1 = line[i + 1][0], y1 = line[i + 1][1];
		const float along = std::max(hypotf(r1 - r0, y1 - y0), 1e-9f), nr = (y1 - y0) / along, ny = -(r1 - r0) / along;
		auto v = [&](float a, float r, float y) { return Corner{ { r * cosf(a), y, r * sinf(a) }, { nr * cosf(a), ny, nr * sinf(a) } }; };
		for (int k = 0; k < parts; k++) {
			const float a = 2 * PI * k / parts, b = 2 * PI * (k + 1) / parts;
			tri(o, v(a, r0, y0), v(a, r1, y1), v(b, r1, y1));
			tri(o, v(a, r0, y0), v(b, r1, y1), v(b, r0, y0));
		}
	}
	return o;
}

// A flat outline of y and z around a middle that sees all of it, with a thickness along X.
Shape slab(const Line &line, float thick) {
	Shape o;
	const float h = thick / 2;
	for (size_t i = 0; i < line.size(); i++) {
		const auto [y0, z0] = line[i];
		const auto [y1, z1] = line[(i + 1) % line.size()];
		const float along = std::max(hypotf(y1 - y0, z1 - z0), 1e-9f);
		const V3 n{ 0, (z1 - z0) / along, -(y1 - y0) / along };
		for (float s : { -1.0f, 1.0f })
			tri(o, { { s * h, 0, 0 }, { s, 0, 0 } }, { { s * h, y0, z0 }, { s, 0, 0 } }, { { s * h, y1, z1 }, { s, 0, 0 } });
		const Corner a{ { -h, y0, z0 }, n }, b{ { h, y0, z0 }, n }, c{ { h, y1, z1 }, n }, d{ { -h, y1, z1 }, n };
		tri(o, a, b, c);
		tri(o, a, c, d);
	}
	return o;
}

Shape put(Shape shape, const M4 &m) {
	for (Corner &c : shape) {
		const V3 p = c.at, n = c.faces;
		const float *v = m.v;
		c.at = { v[0] * p.x + v[4] * p.y + v[8] * p.z + v[12], v[1] * p.x + v[5] * p.y + v[9] * p.z + v[13], v[2] * p.x + v[6] * p.y + v[10] * p.z + v[14] };
		c.faces = { v[0] * n.x + v[4] * n.y + v[8] * n.z, v[1] * n.x + v[5] * n.y + v[9] * n.z, v[2] * n.x + v[6] * n.y + v[10] * n.z };
	}
	return shape;
}
Shape rod(float r, float tall, int parts = 36) { return lathe({ { 0, 0 }, { r, 0 }, { r, tall }, { 0, tall } }, parts); }
Shape ring(float inner, float outer, float wide) { return lathe({ { inner, 0 }, { outer, 0 }, { outer, wide }, { inner, wide }, { inner, 0 } }, 30); }
// Along X instead of Y, with its middle at 0.
Shape along(const Shape &shape, float wide) { return put(shape, turn_z(-PI / 2) * move(0, -wide / 2, 0)); }

Shape spring(float r, float wire, int turns) {
	Shape o;
	const int n = turns * 14, m = 6;
	auto point = [&](int i, int k) {
		const float a = 2 * PI * i / 14, b = 2 * PI * k / m;
		const V3 out{ cosf(a) * cosf(b), sinf(b), sinf(a) * cosf(b) };
		return Corner{ { cosf(a) * r + out.x * wire, float(i) / n, sinf(a) * r + out.z * wire }, out };
	};
	for (int i = 0; i < n; i++)
		for (int k = 0; k < m; k++) {
			tri(o, point(i, k), point(i + 1, k), point(i + 1, k + 1));
			tri(o, point(i, k), point(i + 1, k + 1), point(i, k + 1));
		}
	return o;
}

float lift(float deg, float opens, float closes) {
	float since = fmodf(deg - opens, 720);
	if (since < 0)
		since += 720;
	const float open = closes - opens;
	return since < open ? powf(std::max(sinf(PI * since / open), 0.0f), 1.3f) : 0;
}

struct Look {
	V3 colour;
	float rough, metal;
};
constexpr Look STEEL{ { .56f, .57f, .6f }, .32f, 1 }, FORGED{ { .36f, .35f, .35f }, .55f, .9f }, ALLOY{ { .83f, .84f, .86f }, .38f, 1 }, RINGED{ { .12f, .12f, .13f }, .5f, .8f },
	INLET{ { .7f, .74f, .8f }, .22f, 1 }, OUTLET{ { .55f, .40f, .28f }, .4f, 1 }, COIL{ { .16f, .27f, .5f }, .35f, .6f }, CAM{ { .62f, .6f, .58f }, .25f, 1 }, IRON{ { .2f, .19f, .19f }, .7f, .7f },
	GAS{ { .5f, .5f, .5f }, .3f, 0 }, GLASS{ { .6f, .7f, .8f }, .1f, 0 };

const char *VERTEX = R"(#version 330 core
layout(location=0) in vec3 at; layout(location=1) in vec3 normal;
uniform mat4 model, view; out vec3 n, p;
void main() { vec4 w = model * vec4(at, 1.); p = w.xyz; n = transpose(inverse(mat3(model))) * normal; gl_Position = view * w; })";

// Metal that mirrors a workshop with two long lamps.
const char *PIXEL = R"(#version 330 core
in vec3 n, p; out vec4 result;
uniform vec3 eye, colour, glow; uniform vec4 cut; uniform float rough, metal, glass, grain;
vec3 dice(vec3 c) { c = fract(c * vec3(.1031, .103, .0973)); c += dot(c, c.yxz + 33.33); return fract((c.xxy + c.yxx) * c.zyx); }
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
		vec3 c = floor(spot), k = smoothstep(0., 1., spot - c), bump = vec3(0.);
		for (int i = 0; i < 8; i++) { vec3 o = vec3(i & 1, i >> 1 & 1, i >> 2); vec3 w = mix(1. - k, k, o); bump += dice(c + o) * w.x * w.y * w.z; }
		m = normalize(m + (bump - .5) * fine * .55);
	}
	if (dot(m, v) < 0.) { m = -m; if (cut.xyz != vec3(0.)) paint *= .3; }
	if (cut.xyz != vec3(0.) && over > -.0022) paint = vec3(.95, .58, .03);
	float f = pow(1. - clamp(dot(m, v), 0., 1.), 5.), lamp = max(dot(m, normalize(vec3(.35, .8, .5))), 0.);
	if (glass > 0.) {
		float rim = pow(1. - min(abs(dot(m, v)), 1.), 2.5);
		vec3 c = room(reflect(-v, m), .15) * (.15 + rim) + paint * .1 + glow;
		float a = clamp(glass + rim * .5 + max(glow.r, glow.b), 0., .92);
		result = vec4(pow(min(c, vec3(1.)), vec3(.4545)) * a, a);
		return;
	}
	vec3 base = mix(vec3(.04), paint, metal);
	vec3 c = room(reflect(-v, m), rough) * (base + (1. - base) * f * (1. - rough * .7));
	c += paint * (1. - metal * .75) * (lamp * .9 + .22) + glow;
	c = c / (1. + max(max(c.r, c.g), c.b) * .25);
	result = vec4(pow(min(c, vec3(1.)), vec3(.4545)), 1.);
})";

struct Mesh {
	GLuint box = 0, data = 0;
	GLsizei count = 0;
};
struct Cylinder {
	float at = 0, tilt = 0, x = 0;
	int bank = 0;
};

} // namespace

struct EngineView::Parts {
	GLuint program = 0;
	GLint model = 0, view = 0, eye = 0, colour = 0, glow = 0, rough = 0, metal = 0, glass = 0, grain = 0, cut = 0;
	std::vector<Mesh> made;
	Mesh cheek, pin, main, conrod, piston, grooves, wrist, liner, rim, gas, in, out, cup, coil, shaft, lobe_in, lobe_out, pulley, wheel;
	EngineLayout plan;
	EngineBody body; // Its corners are only in the meshes.
	std::vector<Mesh> around;
	ValveSpec valves;
	std::vector<Cylinder> cylinders;
	float B = 0, R = 0, L = 0, wide = 0, web = 0, head = 0, skirt = 0, deck = 0, open = 0, tall = 0, base = 0, first = 0, last = 0, span = 1, up = 0, mid = 0;
	bool vee = false;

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
		const float s = float(sign) * (vee ? plan.intake_side(which) : 1);
		return bank * move(x, deck + B * .03f, s * B * (four() ? .2f : .24f)) * turn_x(s * (four() ? .3f : .42f));
	}
	bool four() const { return plan.valves == 4; }
	// What is around the moving parts, whole or without the half that is towards the eye.
	void draw_body(float crank, float yaw, bool open) const {
		gl.glUniform1f(glass, 0);
		gl.glUniform3f(glow, 0, 0, 0);
		const float side = !body.cut_top && cosf(yaw) < 0 ? -1.0f : 1.0f;
		if (open)
			gl.glUniform4f(cut, body.cut[0] * side, body.cut[1] * side, body.cut[2] * side, 0);
		for (size_t i = 0; i < around.size(); i++) {
			const BodyPart &p = body.parts[i];
			gl.glUniform1f(grain, p.grain);
			part(around[i], move(0, p.y, p.z) * turn_x(-crank * p.turns * RAD), { { p.colour[0], p.colour[1], p.colour[2] }, p.rough, p.metal });
		}
		gl.glUniform1f(grain, 0);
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
	it->glow = place("glow"), it->rough = place("rough"), it->metal = place("metal"), it->glass = place("glass"), it->grain = place("grain"), it->cut = place("cut");
	return true;
}

void EngineView::build(const EngineSpec &spec) {
	Parts &e = *it;
	if (!e.program)
		return;
	e.clear();
	trace.fill(1e5f);
	heard.fill(false);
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
	const float B = e.B = float(spec.block.bore), R = e.R = float(spec.block.stroke) / 2, L = e.L = float(spec.block.stroke * spec.block.rod_ratio);
	const int count = spec.cylinders();
	e.vee = e.plan.banks.size() > 1;
	const float wide = e.wide = B * (e.vee ? .2f : .28f), pitch = B * (e.vee ? 1.18f : 1.14f), web = e.web = B * .11f;
	const float pin_r = std::max(B * .24f, R * .35f), main_r = B * .29f, head = e.head = B * .34f, skirt = e.skirt = B * .3f;
	const float deck = e.deck = R + L + head + B * .012f, open = e.open = B * .115f;
	(void)deck;
	e.cylinders.assign(size_t(count), {});
	float now = 0;
	for (int i = 0; i < count; i++) {
		e.cylinders[size_t(spec.block.fires[size_t(i)])].at = now;
		now += spec.block.gaps.empty() ? 720.0f / count : float(spec.block.gaps[size_t(i)]);
	}
	int places[2] = {};
	float low = 1e9f, high = -1e9f;
	for (int i = 0; i < count; i++) {
		Cylinder &c = e.cylinders[size_t(i)];
		c.bank = e.plan.bank[size_t(i)];
		c.tilt = e.plan.banks[size_t(c.bank)] * RAD;
		c.x = places[c.bank]++ * pitch + (e.vee ? (c.bank ? 1 : -1) * (wide / 2 + web * .12f) : 0);
		low = std::min(low, c.x), high = std::max(high, c.x);
	}
	for (Cylinder &c : e.cylinders)
		c.x -= (low + high) / 2;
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
			const float a = 2 * PI * i / 72, rr = base + open * lift(a / PI * 360, float(opens), float(closes));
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
	e.lobe_in = e.mesh(lobe(spec.valves.intake_opens, spec.valves.intake_closes));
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

	const float reach = e.plan.side ? deck : deck + tall + base * 2;
	float sideways = 0, upwards = 0;
	for (float bank : e.plan.banks)
		sideways = std::max(sideways, fabsf(sinf(bank * RAD)) * reach), upwards = std::max(upwards, cosf(bank * RAD) * reach);
	e.span = std::max({ e.last - e.first + B * .9f, 1.1f * (upwards + wheel_r), sideways * 1.5f + B });
	e.up = (upwards - wheel_r) / 2;
	e.mid = (e.first + e.last) / 2 - B * .06f;
}

void EngineView::learn(const esim_cyl_telemetry_t *cylinders, unsigned count) {
	for (unsigned i = 0; i < count; i++) {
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

void EngineView::draw(int x, int y, int width, int height, double rpm, double seconds) {
	const Parts &e = *it;
	if (!e.program || e.cylinders.empty() || width < 8 || height < 8)
		return;
	crank = fmod(crank + rpm * 6 / slower * std::min(seconds, .1), 720);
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
	const float around = hypotf(hypotf(hi[0] - lo[0], hi[1] - lo[1]), hi[2] - lo[2]) * .7f;
	const V3 middle = dressed ? V3{ (lo[0] + hi[0]) / 2, (lo[1] + hi[1]) / 2, (lo[2] + hi[2]) / 2 } : V3{ e.mid, e.up, 0 };
	// Far enough to see all of it, in a tall picture as well as in a wide one.
	const float zoom = 3.2f, a = float(width) / height, distance = (dressed ? around : e.span) * zoom * .5f * std::clamp(1 / a, 1.0f, 1.7f) / float(zoom_in), f = zoom * std::min(1.0f, a), n = distance * .05f, z = distance * 4;
	const M4 lens{ { f / a, 0, 0, 0, 0, f, 0, 0, 0, 0, (z + n) / (n - z), -1, 0, 0, 2 * z * n / (n - z), 0 } };
	const float yaw = float(turn), pitch = float(tilt);
	const V3 from{ middle.x + distance * cosf(pitch) * sinf(yaw), distance * sinf(pitch) + middle.y, middle.z + distance * cosf(pitch) * cosf(yaw) };
	gl.glUniformMatrix4fv(e.view, 1, GL_FALSE, (lens * move(0, 0, -distance) * turn_x(pitch) * turn_y(-yaw) * move(-middle.x, -middle.y, -middle.z)).v);
	gl.glUniform3fv(e.eye, 1, &from.x);
	gl.glUniform1f(e.grain, 0);
	gl.glUniform4f(e.cut, 0, 0, 0, 1);
	if (dressed)
		e.draw_body(float(crank), yaw, shown == Cut);

	const float B = e.B, R = e.R, L = e.L, deck = e.deck, half = (e.wide + e.web) / 2;
	struct Soft {
		const Mesh *mesh;
		M4 where;
		Look look;
		V3 glow;
		float glass;
	};
	std::vector<Soft> soft;
	const M4 main = turn_x(-float(crank) * RAD);
	e.part(e.wheel, move(e.last + B * .12f, 0, 0) * main * size(1, e.body.wheel, e.body.wheel), STEEL);
	e.part(e.pulley, move(dressed ? e.body.pulley_x : e.first - B * .2f, 0, 0) * main * size(1, e.body.pulley, e.body.pulley), IRON);
	const bool inside = shown != Whole || !dressed;
	for (const Cylinder &c : e.cylinders) {
		if (!inside)
			break;
		const float deg = float(fmod(crank - c.at + 720, 720)), t = deg * RAD;
		// All of this is upright, and then leans over with its bank.
		const M4 bank = move(c.x, 0, 0) * turn_x(c.tilt), throws = bank * turn_x(-t);
		const float up = R * cosf(t), side = -R * sinf(t), pin = up + sqrtf(L * L - side * side);
		e.part(e.pin, throws * move(0, R, 0), STEEL);
		for (float s : { -1.0f, 1.0f })
			if (!e.vee || s == (c.bank ? 1 : -1))
				e.part(e.cheek, throws * move(s * half, 0, 0), FORGED);
		e.part(e.conrod, bank * move(0, up, side) * turn_x(-asinf(side / L)), FORGED);
		const M4 piston = bank * move(0, pin, 0);
		e.part(e.piston, piston, ALLOY);
		e.part(e.grooves, piston, RINGED);
		e.part(e.wrist, piston, STEEL);
		const float ins = lift(deg, float(e.valves.intake_opens), float(e.valves.intake_closes)), outs = lift(deg, float(e.valves.exhaust_opens), float(e.valves.exhaust_closes));
		for (int sign : { 1, -1 }) {
			const float opened = (sign > 0 ? ins : outs) * e.open;
			for (int k = 0; k < (e.four() ? 2 : 1); k++) {
				const M4 seat = e.seat(bank, size_t(c.bank), (e.plan.side ? sign * .27f : e.plan.single ? sign * .25f : e.four() ? (k ? .2f : -.2f) : 0) * B, sign), valve = seat * move(0, -opened, 0);
				e.part(sign > 0 ? e.in : e.out, valve, sign > 0 ? INLET : OUTLET);
				e.part(e.cup, valve, STEEL);
				const float low = B * .42f, top = e.tall - B * .03f - opened;
				e.part(e.coil, seat * move(0, low, 0) * size(1, top - low, 1), COIL);
				// The lobe touches the cup, so its middle is one small radius above the closed valve.
				e.part(sign > 0 ? e.lobe_in : e.lobe_out, seat * move(0, e.tall + B * .012f + e.base, 0) * turn_x(-t / 2), CAM);
			}
		}
		// What is in the cylinder: blue for fresh air, orange while it burns, brown on its way out.
		const float spot = deg / 4, part = spot - floorf(spot);
		const float p = trace[size_t(spot) % 180] * (1 - part) + trace[(size_t(spot) + 1) % 180] * part;
		const float hot = std::min(1.0f, sqrtf(std::max(0.0f, p - 1.5e5f) / 5e6f)), roof = deck + B * .02f, low = pin + e.head;
		const V3 glow = deg < 100 || deg > 700 ? V3{ 1.6f * hot, .62f * hot * hot + .1f * hot, .08f * hot }
			: ins > .02f ? V3{ .02f, .06f, .16f * ins + .05f } : outs > .02f ? V3{ .16f * outs, .07f * outs, .04f * outs } : V3{ .05f * hot, .05f * hot, .09f * hot };
		soft.push_back({ &e.gas, bank * move(0, low, 0) * size(1, std::max(roof - low, .0005f), 1), GAS, glow, .015f });
		const float bottom = L - R - e.skirt + B * .08f;
		soft.push_back({ &e.liner, bank * move(0, bottom, 0) * size(1, deck - bottom, 1), GLASS, {}, .03f });
		e.part(e.rim, bank * move(0, deck - B * .03f, 0), STEEL);
		e.part(e.rim, bank * move(0, bottom, 0), STEEL);
	}
	// The bearings and the camshafts go all the way through.
	const float length = e.last - e.first;
	const int bearings = int(e.cylinders.size()) / (e.vee ? 2 : 1);
	for (int i = 0; inside && i <= bearings; i++)
		e.part(e.main, move(e.first + length * i / bearings, 0, 0) * main * size(B * .2f, 1, 1), STEEL);
	for (size_t b = 0; inside && b < e.plan.banks.size(); b++)
		for (int sign : { 1, -1 })
			if (sign > 0 || !(e.plan.single || e.plan.side))
				e.part(e.shaft, e.seat(turn_x(e.plan.banks[b] * RAD), b, 0, sign) * move(0, e.tall + B * .012f + e.base, 0) * turn_x(-float(crank) * RAD / 2) * size(length, 1, 1), CAM);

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
