// An engine of one's own as a resource: the choices of src/core/engine_plan.hpp, in the inspector.
#pragma once
#include <godot_cpp/classes/resource.hpp>

#include "core/engine_plan.hpp"

namespace godot {

class NgenPlan : public Resource {
	GDCLASS(NgenPlan, Resource)

public:
	ngen::EnginePlan plan;

	// Works out the whole engine, which takes a second or two, and keeps it. A game then has it at once.
	bool build();
	// What build() would keep. Empty when these choices make no engine.
	String work_out() const;
	bool is_built() const { return !built.is_empty() && built_from == get_choices(); }
	String get_choices() const;

#define NGEN_CHOICE(TYPE, NAME, FIELD, KIND, ANEW) \
	void set_##NAME(TYPE v) { \
		plan.FIELD = KIND(v); \
		put_right(ANEW); \
	} \
	TYPE get_##NAME() const { return TYPE(plan.FIELD); }
	NGEN_CHOICE(int, shape, shape, ngen::Rows, true)
	NGEN_CHOICE(int, fuel, fuel, ngen::Fuel, true)
	NGEN_CHOICE(int, cylinders, cylinders, int, true)
	NGEN_CHOICE(int, rotors, rotors, int, true)
	NGEN_CHOICE(int, ports, ports, ngen::Ports, false)
	NGEN_CHOICE(bool, cross_plane, cross_plane, bool, false)
	NGEN_CHOICE(int, breathing, breathing, ngen::Feed, true)
	NGEN_CHOICE(int, turbo, turbo, ngen::Turbos, false)
	NGEN_CHOICE(double, boost_bar, boost_bar, double, false)
	NGEN_CHOICE(double, bore_mm, bore_mm, double, false)
	NGEN_CHOICE(double, stroke_mm, stroke_mm, double, false)
	NGEN_CHOICE(double, rotor_width_mm, rotor_width_mm, double, false)
	NGEN_CHOICE(double, redline_rpm, redline_rpm, double, false)
	NGEN_CHOICE(double, compression, compression, double, false)
	NGEN_CHOICE(double, intake_cm, intake_cm, double, false)
	NGEN_CHOICE(bool, chambers, chambers, bool, true)
	NGEN_CHOICE(double, tuned, tuned, double, false)
	NGEN_CHOICE(double, header_cm, header_cm, double, false)
	NGEN_CHOICE(double, header_width, header_width, double, false)
	NGEN_CHOICE(double, uneven, uneven, double, false)
	NGEN_CHOICE(bool, two_exhausts, two_exhausts, bool, false)
	NGEN_CHOICE(double, tail_m, tail_m, double, false)
	NGEN_CHOICE(double, tail_width, tail_width, double, false)
#undef NGEN_CHOICE
	// These count from 0 in the inspector.
	void set_cycle(int v) {
		plan.strokes = v == 1 ? 2 : 4;
		put_right(true);
	}
	int get_cycle() const { return plan.strokes == 2; }
	void set_valve(int v) {
		plan.valve = ngen::Vent(v + 1);
		put_right(false);
	}
	int get_valve() const { return int(plan.valve) - 1; }

	void set_built(const String &json) { built = json; }
	String get_built() const { return built; }
	void set_built_from(const String &choices) { built_from = choices; }
	String get_built_from() const { return built_from; }

protected:
	static void _bind_methods();
	void _validate_property(PropertyInfo &property) const;

private:
	void put_right(bool anew);
	String built, built_from;
};

} // namespace godot
