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
// The theme with its panels anywhere from dark (0) to light (1). src/web/index.html has the same sums.
Theme with_panels(const Theme &theme, float light);
float own_light(const Theme &theme); // Where its panels are by themselves: 0 or 1.
ImU32 panel_end(const Theme &theme, bool light); // The darkest and the lightest they get.

} // namespace ngen
