// The sliders, as in src/web/parts.js. Each one changes a copy of the engine as it was built.
#pragma once
#include <string>
#include <vector>

#include "core/topology.hpp"

namespace ngen {

struct Slider {
	const char *name, *about; // Its name, and its key in explain.inc.
	double low, high;
	const char *format; // What the number looks like. Shares are shown as percent.
	double scale;       // From the number to what is shown.
	double (*of)(const EngineSpec &);
	bool (*fits)(const EngineSpec &);
	void (*put)(EngineSpec &, double);
	const char *rotary = nullptr; // Its name for an engine without cams.
};

const std::vector<Slider> &sliders();
// The engine with other parts. Values belong to sliders(), one for each.
EngineSpec with_parts(const EngineSpec &built, const std::vector<double> &values);

} // namespace ngen
