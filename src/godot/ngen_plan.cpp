#include "ngen_plan.hpp"

#include <memory>
#include <vector>

#include <godot_cpp/core/class_db.hpp>

#include "ngen/engine_sim.h"

using namespace godot;
using namespace ngen;

String NgenPlan::get_choices() const {
	return String::utf8(to_json(plan).c_str());
}

String NgenPlan::work_out() const {
	const std::unique_ptr<esim_handle, void (*)(esim_handle *)> sim(esim_create(48000), esim_destroy);
	if (!sim || !esim_load_plan(sim.get(), to_json(plan).c_str()))
		return "";
	std::vector<char> text(esim_get_json(sim.get(), nullptr, 0) + 1);
	esim_get_json(sim.get(), text.data(), uint32_t(text.size()));
	return String::utf8(text.data());
}

bool NgenPlan::build() {
	built = work_out();
	built_from = built.is_empty() ? String() : get_choices();
	emit_changed();
	return !built.is_empty();
}

// After another choice, some of the others may not fit any more. With anew, others are to be seen or can be picked.
void NgenPlan::put_right(bool anew) {
	ngen::put_right(plan);
	if (anew)
		notify_property_list_changed();
	emit_changed();
}

void NgenPlan::_validate_property(PropertyInfo &property) const {
	const String name = property.name;
	const bool rotary = plan.shape == Rows::Rotary, turbo = plan.breathing == Feed::Turbo, chambers = has_chambers(plan);
	const bool ported = plan.strokes == 2 && plan.fuel == Fuel::Petrol;
	auto only = [&](const char *which, bool fits) {
		if (name == which && !fits)
			property.usage &= ~PROPERTY_USAGE_EDITOR;
	};
	only("cylinders", !rotary);
	only("rotors", rotary);
	only("ports", rotary);
	only("fuel", !rotary);
	only("cycle", can_two_stroke(plan.shape));
	only("cross_plane", plan.strokes == 4 && plan.shape == Rows::V90 && plan.cylinders == 8);
	only("turbo", turbo);
	only("valve", turbo);
	only("boost_bar", boosted(plan.breathing));
	only("bore_mm", !rotary);
	only("stroke_mm", !rotary);
	only("rotor_width_mm", rotary);
	only("chambers", ported && !turbo);
	only("tuned", chambers);
	only("header_cm", !chambers);
	only("uneven", rotary ? plan.rotors > 1 : !chambers || plan.cylinders > 1);
	only("two_exhausts", !chambers && two_sided(plan.shape));
	if (name == "cylinders" || name == "rotors") {
		String all;
		for (const int count : counts_of(plan))
			all += (all.is_empty() ? "" : ",") + String::num_int64(count) + ":" + String::num_int64(count);
		property.hint_string = all;
	} else if (name == "breathing") {
		static const char *const NAMES[] = { "Turbo", "One throttle", "A trumpet each", "Roots supercharger", "Screw supercharger", "Centrifugal supercharger" };
		String all;
		for (const Feed feed : feeds_of(plan))
			all += (all.is_empty() ? "" : ",") + String(NAMES[int(feed)]) + ":" + String::num_int64(int(feed));
		property.hint_string = all;
	} else if (name == "turbo" && !can_split_turbo(plan)) {
		property.hint_string = "One that fits,Small,Big";
	} else if (name == "compression" || name == "redline_rpm") {
		const bool revs = name == "redline_rpm";
		const Range range = revs ? revs_of(plan) : compression_of(plan);
		property.hint_string = String::num(range.low) + "," + String::num(range.high) + (revs ? ",10,suffix:rpm" : ",0.1,suffix:to 1");
	}
}

void NgenPlan::_bind_methods() {
	ClassDB::bind_method(D_METHOD("build"), &NgenPlan::build);
	ClassDB::bind_method(D_METHOD("is_built"), &NgenPlan::is_built);
	ClassDB::bind_method(D_METHOD("get_choices"), &NgenPlan::get_choices);
#define NGEN_BIND(NAME, ...) \
	ClassDB::bind_method(D_METHOD("set_" #NAME, "value"), &NgenPlan::set_##NAME); \
	ClassDB::bind_method(D_METHOD("get_" #NAME), &NgenPlan::get_##NAME); \
	ADD_PROPERTY(PropertyInfo(__VA_ARGS__), "set_" #NAME, "get_" #NAME);
#define NGEN_LIST(NAME, CHOICES) NGEN_BIND(NAME, Variant::INT, #NAME, PROPERTY_HINT_ENUM, CHOICES)
#define NGEN_SIZE(NAME, RANGE) NGEN_BIND(NAME, Variant::FLOAT, #NAME, PROPERTY_HINT_RANGE, RANGE)
	// A scene sets them in this order, and each may only be limited by those before it.
	NGEN_LIST(shape, "In one row,V of 60 degrees,V of 72 degrees,V of 90 degrees,Flat,V of 45 degrees,VR: a very narrow V,W: two narrow Vs,Radial: a star,Rotary (Wankel)")
	NGEN_LIST(fuel, "Petrol,Diesel")
	NGEN_LIST(cycle, "Four stroke,Two stroke")
	NGEN_LIST(cylinders, "4:4")
	NGEN_LIST(rotors, "2:2")
	NGEN_LIST(ports, "Side: calm,Bridge: lumpy idle,Peripheral: racing")
	NGEN_BIND(cross_plane, Variant::BOOL, "cross_plane")
	NGEN_LIST(breathing, "One throttle:1")
	NGEN_LIST(turbo, "One that fits,Small,Big,Twin turbo,Twin scroll")
	NGEN_LIST(valve, "Open,Recirculating,None: flutters")
	NGEN_SIZE(boost_bar, "0.2,2,0.05,suffix:bar")
	NGEN_SIZE(bore_mm, "40,140,1,suffix:mm")
	NGEN_SIZE(stroke_mm, "35,150,1,suffix:mm")
	NGEN_SIZE(rotor_width_mm, "50,100,1,suffix:mm")
	NGEN_SIZE(redline_rpm, "1800,20000,10,suffix:rpm")
	NGEN_SIZE(compression, "6,22,0.1,suffix:to 1")
	ADD_GROUP("Pipes", "");
	NGEN_SIZE(intake_cm, "5,80,1,suffix:cm")
	NGEN_BIND(chambers, Variant::BOOL, "chambers")
	NGEN_SIZE(tuned, "0.5,1.1,0.01")
	NGEN_SIZE(header_cm, "10,120,1,suffix:cm")
	NGEN_SIZE(header_width, "0.5,2,0.05,suffix:x")
	NGEN_SIZE(uneven, "0,1,0.05")
	NGEN_BIND(two_exhausts, Variant::BOOL, "two_exhausts")
	NGEN_SIZE(tail_m, "0.3,4,0.1,suffix:m")
	NGEN_SIZE(tail_width, "0.4,2,0.05,suffix:x")
	ADD_GROUP("", "");
	NGEN_BIND(built, Variant::STRING, "built", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE)
	NGEN_BIND(built_from, Variant::STRING, "built_from", PROPERTY_HINT_NONE, "", PROPERTY_USAGE_STORAGE)
#undef NGEN_SIZE
#undef NGEN_LIST
#undef NGEN_BIND
}
