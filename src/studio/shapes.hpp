// The few shapes that the engine views are made of, as triangles, and where they go. Metres.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace ngen {

inline constexpr float PI = 3.14159265358979f, RAD = PI / 180;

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
inline M4 move(float x, float y, float z) { return { { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, x, y, z, 1 } }; }
inline M4 size(float x, float y, float z) { return { { x, 0, 0, 0, 0, y, 0, 0, 0, 0, z, 0, 0, 0, 0, 1 } }; }
inline M4 turn_x(float a) { return { { 1, 0, 0, 0, 0, cosf(a), sinf(a), 0, 0, -sinf(a), cosf(a), 0, 0, 0, 0, 1 } }; }
inline M4 turn_y(float a) { return { { cosf(a), 0, -sinf(a), 0, 0, 1, 0, 0, sinf(a), 0, cosf(a), 0, 0, 0, 0, 1 } }; }
inline M4 turn_z(float a) { return { { cosf(a), sinf(a), 0, 0, -sinf(a), cosf(a), 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 } }; }

// --- Shapes: corners with the way they face
struct Corner {
	V3 at, faces;
};
using Shape = std::vector<Corner>;
using Line = std::vector<std::array<float, 2>>;

inline void tri(Shape &o, const Corner &a, const Corner &b, const Corner &c) { o.insert(o.end(), { a, b, c }); }
inline void add(Shape &o, const Shape &more) { o.insert(o.end(), more.begin(), more.end()); }

// Turns an outline of radius and height around Y. Corners stay sharp.
inline Shape lathe(const Line &line, int parts = 36) {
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
inline Shape slab(const Line &line, float thick) {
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

inline Shape put(Shape shape, const M4 &m) {
	for (Corner &c : shape) {
		const V3 p = c.at, n = c.faces;
		const float *v = m.v;
		c.at = { v[0] * p.x + v[4] * p.y + v[8] * p.z + v[12], v[1] * p.x + v[5] * p.y + v[9] * p.z + v[13], v[2] * p.x + v[6] * p.y + v[10] * p.z + v[14] };
		c.faces = { v[0] * n.x + v[4] * n.y + v[8] * n.z, v[1] * n.x + v[5] * n.y + v[9] * n.z, v[2] * n.x + v[6] * n.y + v[10] * n.z };
	}
	return shape;
}
inline Shape rod(float r, float tall, int parts = 36) { return lathe({ { 0, 0 }, { r, 0 }, { r, tall }, { 0, tall } }, parts); }
inline Shape ring(float inner, float outer, float wide) { return lathe({ { inner, 0 }, { outer, 0 }, { outer, wide }, { inner, wide }, { inner, 0 } }, 30); }
// Along X instead of Y, with its middle at 0.
inline Shape along(const Shape &shape, float wide) { return put(shape, turn_z(-PI / 2) * move(0, -wide / 2, 0)); }

inline Shape spring(float r, float wire, int turns) {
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

struct Look {
	V3 colour;
	float rough, metal;
};
inline constexpr Look STEEL{ { .56f, .57f, .6f }, .32f, 1 }, FORGED{ { .36f, .35f, .35f }, .55f, .9f }, ALLOY{ { .83f, .84f, .86f }, .38f, 1 }, RINGED{ { .12f, .12f, .13f }, .5f, .8f },
	INLET{ { .7f, .74f, .8f }, .22f, 1 }, OUTLET{ { .55f, .40f, .28f }, .4f, 1 }, COIL{ { .16f, .27f, .5f }, .35f, .6f }, CAM{ { .62f, .6f, .58f }, .25f, 1 }, IRON{ { .2f, .19f, .19f }, .7f, .7f },
	GAS{ { .5f, .5f, .5f }, .3f, 0 }, GLASS{ { .6f, .7f, .8f }, .1f, 0 };

} // namespace ngen
