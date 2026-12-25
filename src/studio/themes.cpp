#include "themes.hpp"

#include <cmath>
#include <cstdlib>

namespace ngen {

namespace {

// Written as on the web page: #rrggbb.
struct Hex {
	ImU32 colour;
	Hex(const char *text) {
		const unsigned long c = strtoul(text + 1, nullptr, 16);
		colour = IM_COL32(c >> 16 & 255, c >> 8 & 255, c & 255, 255);
	}
	operator ImU32() const { return colour; }
};

struct Row {
	const char *key, *title;
	Hex c[18];
};

constexpr ImU32 WHITE = IM_COL32(255, 255, 255, 255), BLACK = IM_COL32(0, 0, 0, 255);

ImU32 between(ImU32 a, ImU32 b, float share) {
	ImU32 made = 0;
	for (int bits = 0; bits < 32; bits += 8) {
		const float from = float(a >> bits & 255), to = float(b >> bits & 255);
		made |= ImU32(std::lround(from + (to - from) * share)) << bits;
	}
	return made;
}

// How bright the eye finds it, and how far two colours stand apart: 1 is not at all, and text needs 4.5.
float bright(ImU32 colour) {
	auto part = [&](int shift) {
		const float v = float(colour >> shift & 255) / 255;
		return v <= 0.04045f ? v / 12.92f : std::pow((v + 0.055f) / 1.055f, 2.4f);
	};
	return 0.2126f * part(IM_COL32_R_SHIFT) + 0.7152f * part(IM_COL32_G_SHIFT) + 0.0722f * part(IM_COL32_B_SHIFT);
}
float apart(ImU32 a, ImU32 b) {
	const float x = bright(a) + 0.05f, y = bright(b) + 0.05f;
	return x > y ? x / y : y / x;
}

// Goes towards black or white only as far as it takes to be seen.
ImU32 seen(ImU32 colour, ImU32 towards, ImU32 on, float least) {
	for (int i = 0; i < 20; i++) {
		const ImU32 tried = between(colour, towards, float(i) / 20);
		if (apart(tried, on) >= least)
			return tried;
	}
	return towards;
}

} // namespace

float own_light(const Theme &theme) { return bright(theme.face) > bright(theme.ink) ? 1.0f : 0.0f; }

ImU32 panel_end(const Theme &theme, bool light) {
	const bool own = own_light(theme) > 0.5f;
	if (light)
		return own ? theme.face : theme.lit;
	return own ? between(between(BLACK, theme.ground, 0.35f), IM_COL32(31, 35, 39, 255), 0.5f) : theme.face;
}

Theme with_panels(const Theme &theme, float light) {
	if (std::fabs(light - own_light(theme)) < 0.005f)
		return theme;
	Theme t = theme;
	t.face = between(panel_end(theme, false), panel_end(theme, true), light);
	const bool dark = apart(t.face, WHITE) > apart(t.face, BLACK);
	const ImU32 strong = dark ? WHITE : BLACK, weak = dark ? BLACK : WHITE;
	t.ink = seen(dark ? IM_COL32(228, 231, 234, 255) : IM_COL32(27, 30, 33, 255), strong, t.face, 9);
	// Lists and buttons stand out towards the text, or away from it where that would swallow the text.
	auto shade = [&](float much) {
		const ImU32 tried = between(t.face, t.ink, much);
		return apart(tried, t.ink) >= 4.5f ? tried : between(t.face, weak, much);
	};
	t.field = shade(0.09f), t.over = t.line = shade(0.15f), t.steel = shade(0.25f);
	t.box = between(t.face, weak, dark ? 0.15f : 0.5f);
	t.soft = seen(between(t.ink, t.face, 0.35f), strong, t.face, 4.5f);
	t.accent = seen(theme.accent, strong, t.field, 3), t.red = seen(theme.red, strong, t.face, 3);
	return t;
}

const std::vector<Theme> &themes() {
	static const std::vector<Theme> all = [] {
		const Row rows[] = {
#include "../themes.inc"
		};
		std::vector<Theme> made;
		for (const auto &[key, title, c] : rows)
			made.push_back({ key, title, c[0], c[1], c[2], c[3], c[4], c[5], c[6], c[7], c[8], c[9], c[10], c[11], c[12], c[13], c[14], c[15], c[16], c[17] });
		return made;
	}();
	return all;
}

} // namespace ngen
