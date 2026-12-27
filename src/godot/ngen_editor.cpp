#include "ngen_editor.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

#include <godot_cpp/classes/audio_server.hpp>
#include <godot_cpp/classes/audio_stream_player.hpp>
#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/editor_inspector_plugin.hpp>
#include <godot_cpp/classes/editor_plugin.hpp>
#include <godot_cpp/classes/editor_plugin_registration.hpp>
#include <godot_cpp/classes/editor_property.hpp>
#include <godot_cpp/classes/editor_undo_redo_manager.hpp>
#include <godot_cpp/classes/font.hpp>
#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/h_slider.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/classes/option_button.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/v_box_container.hpp>
#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/godot.hpp>

#include "core/even_line.hpp"
#include "ngen_engine.hpp"

namespace godot {

// --- The dyno

class NgenGraph : public Control {
	GDCLASS(NgenGraph, Control)

public:
	std::vector<float> rpm, nm;
	double from = 0, to = 1;
	void _draw() override;

protected:
	static void _bind_methods() {}
};

void NgenGraph::_draw() {
	const size_t count = rpm.size();
	if (count < 2 || to <= from)
		return;
	const Vector2 size = get_size();
	const Ref<Font> font = get_theme_default_font();
	const Color torque = get_theme_color("accent_color", "Editor"), power = get_theme_color("warning_color", "Editor");
	Color faint = get_theme_color("font_color", "Label");
	faint.a = 0.25;
	std::vector<double> nms, hps;
	for (int x = 0; x <= int(size.x); x += 2) {
		const double at = from + (to - from) * x / size.x;
		size_t i = 0;
		while (i + 2 < count && rpm[i + 1] < at)
			i++;
		nms.push_back(std::max(0.0, ngen::even_line([&](size_t k) { return double(rpm[k]); }, [&](size_t k) { return double(nm[k]); }, count, i, at)));
		hps.push_back(nms.back() * at / 7121);
	}
	const double most_nm = std::max(1.0, *std::max_element(nms.begin(), nms.end())), most_hp = std::max(1.0, *std::max_element(hps.begin(), hps.end()));
	for (int turns = 1000; turns < to; turns += to > 12000 ? 4000 : to > 6000 ? 2000 : 1000)
		if (turns > from) {
			const float x = float((turns - from) / (to - from) * size.x);
			draw_line(Vector2(x, 0), Vector2(x, size.y), faint);
			draw_string(font, Vector2(x + 3, size.y - 3), String::num_int64(turns), HORIZONTAL_ALIGNMENT_LEFT, -1, 11, faint);
		}
	auto line = [&](const std::vector<double> &values, double most, const Color &colour) {
		PackedVector2Array points;
		for (size_t i = 0; i < values.size(); i++)
			points.push_back(Vector2(float(i * 2), float(size.y * (0.96 - 0.86 * values[i] / most))));
		draw_polyline(points, colour, 2, true);
	};
	line(nms, most_nm, torque);
	line(hps, most_hp, power);
}

// --- Listening to a node in the inspector

class NgenPanel : public VBoxContainer {
	GDCLASS(NgenPanel, VBoxContainer)

public:
	void show(NgenEngine *which);
	void _process(double delta) override;

protected:
	static void _bind_methods() {}

private:
	void listen(bool on);
	void load();
	void read_dyno();
	String choice() const;
	NgenEngine *engine() const { return Object::cast_to<NgenEngine>(ObjectDB::get_instance(node)); }

	uint64_t node = 0;
	NgenSim sim;
	String loaded; // What was picked when it loaded.
	bool fine = false, measuring = false;
	double since = 1;
	AudioStreamPlayer *speaker = nullptr;
	Button *play = nullptr;
	HSlider *gas = nullptr;
	Label *words = nullptr, *revs = nullptr;
	NgenGraph *graph = nullptr;
};

void NgenPanel::show(NgenEngine *which) {
	node = which->get_instance_id();
	HBoxContainer *row = memnew(HBoxContainer);
	add_child(row);
	play = memnew(Button);
	play->set_text("Listen");
	play->set_toggle_mode(true);
	play->set_tooltip_text("Plays this engine here, with all the settings below. They can change while it runs.");
	play->connect("toggled", callable_mp(this, &NgenPanel::listen));
	row->add_child(play);
	gas = memnew(HSlider);
	gas->set_max(1);
	gas->set_step(0.01);
	gas->set_h_size_flags(SIZE_EXPAND_FILL);
	gas->set_v_size_flags(SIZE_SHRINK_CENTER);
	gas->set_tooltip_text("Gas");
	row->add_child(gas);
	revs = memnew(Label);
	revs->set_custom_minimum_size(Vector2(76, 0));
	revs->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_RIGHT);
	row->add_child(revs);
	graph = memnew(NgenGraph);
	graph->set_custom_minimum_size(Vector2(0, 90));
	graph->set_tooltip_text("Torque in blue and power in yellow at full gas, over the revs. Each is drawn as high as it gets.");
	graph->set_mouse_filter(MOUSE_FILTER_PASS);
	add_child(graph);
	words = memnew(Label);
	words->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
	add_child(words);
	speaker = memnew(AudioStreamPlayer);
	add_child(speaker);
	set_process(true);
}

String NgenPanel::choice() const {
	const NgenEngine *of = engine();
	if (!of)
		return "";
	switch (of->get_engine_source()) {
		case NgenEngine::OWN: return of->get_own_engine().is_valid() && of->get_own_engine()->is_built() ? "own " + of->get_own_engine()->get_built_from() : String();
		case NgenEngine::FILE: return of->get_engine_file().is_valid() ? "file " + String::num_uint64(of->get_engine_file()->get_instance_id()) : String();
	}
	return "preset " + of->get_preset();
}

void NgenPanel::load() {
	loaded = choice();
	fine = false;
	if (!loaded.is_empty()) {
		if (!sim) {
			const float rate = std::clamp(float(AudioServer::get_singleton()->get_mix_rate()), 16000.0f, 192000.0f);
			sim = NgenSim(esim_create(rate), esim_destroy);
			if (!sim)
				return;
			Ref<NgenStream> stream;
			stream.instantiate();
			stream->sim = sim;
			stream->rate = rate;
			speaker->set_stream(stream);
		}
		engine()->sound_into(sim.get());
		fine = engine()->load_into(sim.get());
	}
	play->set_disabled(!fine);
	graph->set_visible(fine);
	if (fine) {
		measuring = true;
		since = 1;
	} else {
		play->set_pressed(false);
		words->set_text(!loaded.is_empty() ? "This engine can't be loaded." : engine()->get_engine_source() == NgenEngine::OWN ? "Choose its parts under Own Engine, and press BUILD." : "Pick an Engine File.");
	}
}

void NgenPanel::read_dyno() {
	esim_engine_info_t info;
	if (!esim_get_engine_info(sim.get(), &info))
		return;
	graph->rpm.resize(128);
	graph->nm.resize(128);
	const uint32_t count = esim_get_dyno(sim.get(), graph->rpm.data(), graph->nm.data(), 128);
	graph->rpm.resize(count);
	graph->nm.resize(count);
	graph->from = count ? graph->rpm.front() : 0;
	graph->to = count ? graph->rpm.back() : 1;
	graph->queue_redraw();
	measuring = esim_dyno_busy(sim.get());
	char text[200];
	snprintf(text, sizeof text, "%.1f litres, %.0f hp at %.0f rpm, %.0f Nm at %.0f rpm%s", info.litres, info.max_power_hp, info.max_power_rpm, info.max_torque_nm, info.max_torque_rpm, measuring ? " (still measuring)" : "");
	words->set_text(text);
}

void NgenPanel::listen(bool on) {
	play->set_text(on ? "Stop" : "Listen");
	if (!sim)
		return;
	if (on) {
		esim_reset_state(sim.get(), 0);
		speaker->play();
	} else {
		speaker->stop();
		revs->set_text("");
	}
}

void NgenPanel::_process(double delta) {
	NgenEngine *of = engine();
	if (!of || !is_visible_in_tree())
		return;
	if (choice() != loaded || (!fine && loaded.is_empty() && words->get_text().is_empty()))
		load();
	since += delta;
	const bool often = since > 0.5;
	if (often) {
		since = 0;
		of->update_configuration_warnings(); // The wheels around it may have changed.
	}
	if (!fine)
		return;
	const bool on = play->is_pressed();
	if (on) {
		of->sound_into(sim.get());
		esim_controls_t c{};
		c.throttle = float(gas->get_value());
		c.automatic = c.ignition_on = 1;
		c.antilag = of->get_antilag();
		c.seat_blend = float(of->get_in_cabin());
		c.condition = float(of->get_condition());
		esim_set_controls(sim.get(), &c);
	}
	if (on || measuring)
		esim_step_physics(sim.get(), float(std::min(delta, 0.1)));
	if (on) {
		esim_telemetry_t now;
		esim_get_telemetry(sim.get(), &now);
		revs->set_text(String::num_int64(int64_t(std::round(now.rpm / 10) * 10)) + " rpm");
	}
	if (often && measuring)
		read_dyno();
}

// --- Building an engine of one's own

class NgenBuilder : public VBoxContainer {
	GDCLASS(NgenBuilder, VBoxContainer)

public:
	void show(NgenPlan *of, EditorUndoRedoManager *its_history);
	void _process(double delta) override;

protected:
	static void _bind_methods() {}

private:
	void pressed();
	Ref<NgenPlan> plan;
	EditorUndoRedoManager *history = nullptr;
	Button *build = nullptr;
	int waits = 0; // Frames until it starts, so that the button can say so first.
	bool failed = false;
};

void NgenBuilder::show(NgenPlan *of, EditorUndoRedoManager *its_history) {
	plan = Ref<NgenPlan>(of);
	history = its_history;
	build = memnew(Button);
	build->set_tooltip_text("Works out the whole engine from the choices below, and keeps it in the scene. It takes a second or two.");
	build->connect("pressed", callable_mp(this, &NgenBuilder::pressed));
	add_child(build);
	set_process(true);
}

void NgenBuilder::pressed() {
	waits = 3;
	failed = false;
}

void NgenBuilder::_process(double) {
	if (plan.is_null())
		return;
	const bool built = plan->is_built();
	build->set_disabled(built || waits > 0);
	build->set_text(waits > 0 ? "Building..." : built ? "Built" : failed ? "These parts don't make an engine" : "BUILD");
	if (waits <= 0 || --waits > 0)
		return;
	const String json = plan->work_out();
	failed = json.is_empty();
	if (failed)
		return;
	// Through the history, so that Godot knows that there is something to save.
	history->create_action("Build engine", UndoRedo::MERGE_DISABLE, plan.ptr());
	history->add_do_property(plan.ptr(), "built", json);
	history->add_do_property(plan.ptr(), "built_from", plan->get_choices());
	history->add_undo_property(plan.ptr(), "built", plan->get_built());
	history->add_undo_property(plan.ptr(), "built_from", plan->get_built_from());
	history->commit_action();
}

// --- The presets by the names of the cars

class NgenPresetList : public EditorProperty {
	GDCLASS(NgenPresetList, EditorProperty)

public:
	void fill();
	void _update_property() override;

protected:
	static void _bind_methods() {}

private:
	void picked(int index) { emit_changed(get_edited_property(), String(esim_preset_name(uint32_t(index)))); }
	OptionButton *list = nullptr;
};

void NgenPresetList::fill() {
	list = memnew(OptionButton);
	list->set_clip_text(true);
	list->set_fit_to_longest_item(false);
	for (uint32_t i = 0; i < esim_preset_count(); i++)
		list->add_item(esim_preset_title(i));
	list->connect("item_selected", callable_mp(this, &NgenPresetList::picked));
	add_child(list);
	add_focusable(list);
}

void NgenPresetList::_update_property() {
	const String now = get_edited_object()->get(get_edited_property());
	list->select(-1);
	for (uint32_t i = 0; i < esim_preset_count(); i++)
		if (now == esim_preset_name(i))
			list->select(int(i));
}

// --- What puts them into the inspector

class NgenInspector : public EditorInspectorPlugin {
	GDCLASS(NgenInspector, EditorInspectorPlugin)

public:
	EditorUndoRedoManager *history = nullptr;
	bool _can_handle(Object *of) const override { return Object::cast_to<NgenEngine>(of) || Object::cast_to<NgenPlan>(of); }
	void _parse_begin(Object *of) override {
		if (NgenEngine *engine = Object::cast_to<NgenEngine>(of)) {
			NgenPanel *panel = memnew(NgenPanel);
			panel->show(engine);
			add_custom_control(panel);
		} else if (NgenPlan *plan = Object::cast_to<NgenPlan>(of)) {
			NgenBuilder *builder = memnew(NgenBuilder);
			builder->show(plan, history);
			add_custom_control(builder);
		}
	}
	bool _parse_property(Object *of, Variant::Type, const String &name, PropertyHint, const String &, BitField<PropertyUsageFlags>, bool) override {
		if (name != "preset" || !Object::cast_to<NgenEngine>(of))
			return false;
		NgenPresetList *list = memnew(NgenPresetList);
		list->fill();
		add_property_editor(name, list);
		return true;
	}

protected:
	static void _bind_methods() {}
};

class NgenEditor : public EditorPlugin {
	GDCLASS(NgenEditor, EditorPlugin)

public:
	void _enter_tree() override {
		ProjectSettings *settings = ProjectSettings::get_singleton();
		const int usual = NgenEngine::get_most_live();
		if (!settings->has_setting(NGEN_MOST_LIVE))
			settings->set_setting(NGEN_MOST_LIVE, usual);
		settings->set_initial_value(NGEN_MOST_LIVE, usual);
		settings->set_as_basic(NGEN_MOST_LIVE, true);
		Dictionary about;
		about["name"] = NGEN_MOST_LIVE;
		about["type"] = Variant::INT;
		about["hint"] = PROPERTY_HINT_RANGE;
		about["hint_string"] = "1,16,1,or_greater";
		settings->add_property_info(about);
		inspector.instantiate();
		inspector->history = get_undo_redo();
		add_inspector_plugin(inspector);
	}
	void _exit_tree() override {
		remove_inspector_plugin(inspector);
		inspector.unref();
	}

protected:
	static void _bind_methods() {}

private:
	Ref<NgenInspector> inspector;
};

// --- The words that show when the mouse rests on a setting, and in Godot's own help

struct Explained {
	const char *key, *title, *text;
};
static const Explained ALL[] = {
#include "explain.inc"
};
struct Setting {
	const char *name;
	const char *key;  // In explain.inc, or null.
	const char *more; // Also, or instead.
};
static const Setting NODE[] = {
#define NGEN_NODE
#include "words.inc"
#undef NGEN_NODE
}, PLAN[] = {
#define NGEN_PLAN
#include "words.inc"
#undef NGEN_PLAN
};

template <size_t COUNT>
static std::string help_for(const char *name, const char *parent, const char *brief, const Setting (&settings)[COUNT]) {
	auto safe = [](const std::string &text) {
		std::string to;
		for (const char c : text)
			to += c == '&' ? "&amp;" : c == '<' ? "&lt;" : c == '>' ? "&gt;" : c == '"' ? "&quot;" : std::string(1, c);
		return to;
	};
	std::string xml = std::string("<?xml version=\"1.0\" encoding=\"UTF-8\" ?>\n<class name=\"") + name + "\" inherits=\"" + parent + "\"><brief_description>" + safe(brief)
		+ "</brief_description><description>" + safe(brief) + "</description><tutorials><link title=\"Ngen in Godot\">https://github.com/LordJTE/ngen/tree/main/examples/godot</link></tutorials><methods></methods><members>";
	for (const Setting &one : settings) {
		std::string text;
		for (const Explained &each : ALL)
			if (one.key && !strcmp(each.key, one.key))
				text = each.text;
		if (one.more)
			text += (text.empty() ? "" : " ") + std::string(one.more);
		xml += std::string("<member name=\"") + one.name + "\" type=\"Variant\" setter=\"set_" + one.name + "\" getter=\"get_" + one.name + "\">" + safe(text) + "</member>";
	}
	return xml + "</members></class>";
}

void start_ngen_editor() {
	GDREGISTER_INTERNAL_CLASS(NgenGraph);
	GDREGISTER_INTERNAL_CLASS(NgenPanel);
	GDREGISTER_INTERNAL_CLASS(NgenBuilder);
	GDREGISTER_INTERNAL_CLASS(NgenPresetList);
	GDREGISTER_INTERNAL_CLASS(NgenInspector);
	GDREGISTER_INTERNAL_CLASS(NgenEditor);
	EditorPlugins::add_by_type<NgenEditor>();
	for (const std::string &xml : {
			 help_for("NgenEngine", "AudioStreamPlayer3D", "A car engine that makes its own sound, and turns the wheels of the VehicleBody3D that it is in.", NODE),
			 help_for("NgenPlan", "Resource", "An engine of your own from a few choices. Everything else follows from them.", PLAN) })
		gdextension_interface::editor_help_load_xml_from_utf8_chars_and_len(xml.data(), int64_t(xml.size()));
}

void stop_ngen_editor() {
	EditorPlugins::remove_by_type<NgenEditor>();
}

} // namespace godot
