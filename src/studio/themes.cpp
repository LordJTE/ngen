#include "themes.hpp"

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

} // namespace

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
