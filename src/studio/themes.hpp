// The colours of the window, from src/themes.inc.
#pragma once
#include <string>
#include <vector>

#include <imgui.h>

namespace ngen {

struct Theme {
	std::string key, title;
	ImU32 ground, deep, hover, bright, pale, face, ink, soft, field, over, line, box, lit, lit_ink, steel, pedal, accent, red;
};

const std::vector<Theme> &themes(); // The first one is for who hasn't picked any.

} // namespace ngen
