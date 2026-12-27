#include "studio_app.hpp"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstring>
#include <fstream>
#include <memory>
#include <stdexcept>

#include <imgui.h>
#include <implot.h>
#include <nlohmann/json.hpp>

#include "core/cfd_dyno.hpp"
#include "core/even_line.hpp"
#include "core/loops.hpp"
#include "core/real_voice.hpp"
#include "core/sound_pack.hpp"
#include "downloads.hpp"
#include "explain.hpp"
#include "parts.hpp"

namespace ngen {

namespace {

// The rest of the colours are those of the theme. Dark text goes on the yellow, and on the pedals.
constexpr ImU32 GO = IM_COL32(244, 194, 27, 255), STOP = IM_COL32(224, 83, 63, 255), DARK = IM_COL32(27, 23, 22, 255);
constexpr float PI = 3.14159265f;
const char *const OWN = "own"; // What build() calls the engine of a plan.

ImVec4 mix(ImU32 colour, float light = 1) {
	ImVec4 c = ImGui::ColorConvertU32ToFloat4(colour);
	return { std::min(c.x * light, 1.0f), std::min(c.y * light, 1.0f), std::min(c.z * light, 1.0f), c.w };
}

ImU32 thin(ImU32 colour, unsigned char alpha) { return (colour & ~IM_COL32_A_MASK) | ImU32(alpha) << IM_COL32_A_SHIFT; }

void middle_text(ImDrawList *draw, ImFont *font, float size, ImVec2 at, ImU32 colour, const char *text) {
	const ImVec2 wide = font->CalcTextSizeA(size, FLT_MAX, 0, text);
	draw->AddText(font, size, { at.x - wide.x / 2, at.y - wide.y / 2 }, colour, text);
}

std::string settings_file() {
	char *folder = SDL_GetPrefPath("Ngen", "Studio");
	const std::string path = folder ? std::string(folder) + "settings.json" : "";
	SDL_free(folder);
	return path;
}

// A name, its number on the right, and a slim slider under them.
bool slim_slider(const char *title, const char *key, float &value, float low, float high, const char *format) {
	char text[64];
	snprintf(text, sizeof text, format, value);
	ImGui::TextUnformatted(title);
	explain(key);
	ImGui::SameLine(ImGui::GetContentRegionMax().x - ImGui::CalcTextSize(text).x);
	ImGui::TextUnformatted(text);
	ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, { 0, 0 });
	const bool moved = ImGui::SliderFloat((std::string("##") + title).c_str(), &value, low, high, "", ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_NoInput);
	ImGui::PopStyleVar();
	explain(key);
	return moved;
}

// A line above a picture, which says how to read it.
void caption(const char *text, const char *key) {
	ImGui::TextDisabled("%s  (?)", text);
	explain(key);
}

constexpr ImGuiWindowFlags PANEL = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus;

} // namespace

StudioApp::StudioApp() : pack_work(std::make_unique<LoopWork>()) {}

StudioApp::~StudioApp() {
	pack_work->stop = true;
	audio.stop(); // First, because it uses the engine.
	if (sim)
		esim_destroy(sim);
	if (pad)
		SDL_GameControllerClose(pad);
}

bool StudioApp::start(bool silent, std::string &why) {
	look_like_the_page();
	sim = esim_create(AudioWorker::RATE);
	if (!sim) {
		why = "the engine doesn't start";
		return false;
	}
	if (!view.start()) {
		why = "this computer can't draw with OpenGL 3.3";
		return false;
	}
	if (!silent)
		load_saved();
	audio.volume = volume;
	esim_set_recordings(sim, recordings);
	esim_set_place(sim, esim_place_t(place));
	esim_set_turbo_sound(sim, turbo);
	esim_set_screamer(sim, screamer);
	esim_set_tyre_sound(sim, tyres);
	esim_set_gear_sound(sim, gears);
	esim_set_wind_sound(sim, wind);
	set_sound(sound);
	kept = values;
	if (name == OWN) {
		// Something has to run until it is worked out.
		choose("subaru_impreza_wrx");
		choose(OWN);
		restoring = true;
		return play(silent);
	}
	choose(name);
	if (kept.size() == values.size() && kept != values) {
		values = kept;
		forget_dyno();
		tune();
	}
	return play(silent);
}

bool StudioApp::play(bool silent) {
	if (!audio.start(sim, silent))
		trouble = "No sound: " + audio.problem;
	return true;
}

// --- The engine and its driver

void StudioApp::choose(const std::string &wanted) {
	if (wanted == OWN) {
		build_plan(built_plan);
		return;
	}
	EngineSpec spec;
	if (!find_preset(wanted, spec) || !esim_load_preset(sim, spec.name.c_str()))
		return;
	plan_waits = restoring = false;
	unwanted = in_work.valid(); // Somebody chose another one before it was done.
	take(spec, false);
}

void StudioApp::set_plan(const EnginePlan &wanted) {
	plan = wanted;
	restoring = false;
	put_right(plan);
	build_plan(plan);
}

void StudioApp::build_plan(const EnginePlan &wanted) {
	built_plan = wanted;
	plan_waits = true;
}

void StudioApp::work_on_plan() {
	if (in_work.valid() && in_work.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
		EngineSpec made;
		try {
			made = in_work.get();
		} catch (const std::exception &) {
		}
		// When somebody wants another one by now, this one is out of date.
		if (!plan_waits && !unwanted) {
			const bool keep = name == OWN;
			if (made.name.empty())
				trouble = "This engine makes no sound.";
			else if (keep ? esim_tune_json(sim, to_json(made).c_str()) : esim_load_json(sim, to_json(made).c_str()))
				take(made, keep), ever_built = true, put_back(), save();
			else
				trouble = "This engine doesn't run.";
			restoring = false;
		}
		unwanted = false;
	}
	if (plan_waits && !in_work.valid()) {
		plan_waits = false;
		in_work = std::async(std::launch::async, [spec = build(built_plan)]() mutable {
			std::string why;
			// The quick way is about as good, and a tenth of the wait.
			if (!validate(spec, why) || !calibrate(spec, true) || !calibrate_real(spec, true))
				spec.name.clear();
			return spec;
		});
	}
}

void StudioApp::save_sounds() {
	if (packing.valid())
		return;
	pack_work->done = pack_work->all = 0;
	packed.clear(), pack_trouble.clear();
	const Heard heard{ sound == ESIM_SOUND_RECORDED ? Sound::Recorded : Sound::Real, Place(place), recordings, inside ? 1.0f : 0.0f };
	packing = std::async(std::launch::async, [this, heard, folder = save_folder, spec = with_parts(built, values)] {
		const std::vector<Loop> loops = make_loops(spec, heard, AudioWorker::RATE, pack_work.get());
		if (pack_work->stop)
			return std::string();
		for (const Loop &loop : loops)
			if (loop.broken)
				throw std::runtime_error("The gas sums went wrong in " + loop.file + ".");
		return save_download(folder, "ngen_" + pack_name(spec), ".zip", pack_sounds(spec, heard, loops, AudioWorker::RATE));
	});
}

void StudioApp::work_on_sounds() {
	if (!packing.valid() || packing.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
		return;
	try {
		packed = packing.get();
	} catch (const std::exception &e) {
		pack_trouble = e.what();
	}
}

// The sliders of the engine of one's own, as they were saved.
void StudioApp::put_back() {
	if (!restoring || kept.size() != values.size())
		return;
	// Boost and compression, the first two, are in its plan.
	std::copy(kept.begin() + 2, kept.end(), values.begin() + 2);
	forget_dyno();
	tune();
}

// The engine plays already. This is about the window, and the car around it.
void StudioApp::take(const EngineSpec &spec, bool keep_going) {
	name = spec.name;
	built = spec;
	values.clear();
	for (const Slider &s : sliders())
		values.push_back(s.of(built));
	esim_get_engine_info(sim, &info);
	if (!keep_going) {
		car.speed = 0;
		hand_gear = 1;
		backwards = false;
	}
	car.weigh(info.car_mass_kg);
	dirty = false;
	trouble.clear();
	view.build(built);
	view.turn = view.best_turn(), view.tilt = 0.42, view.zoom_in = 1;
	// Another car isn't a change of this one.
	if (!keep_going)
		forget_dyno();
	before = settled;
	read_dyno();
}

void StudioApp::set_part(size_t which, double value) {
	values.at(which) = value;
	tune();
}

void StudioApp::set_sound(int which) {
	// That of the game Gunkride is only for the game, so it can't be picked here.
	which = std::clamp(which, int(ESIM_SOUND_REALISTIC), int(ESIM_SOUND_RECORDED));
	if (esim_set_sound(sim, esim_sound_t(which)))
		sound = which;
	else
		trouble = "This engine can't play that sound.";
}

void StudioApp::tune() {
	dirty = false;
	const EngineSpec wanted = with_parts(built, values);
	if (!esim_tune_json(sim, to_json(wanted).c_str())) {
		trouble = "The engine refuses these parts.";
		return;
	}
	trouble = knock_share(wanted, wanted.redline_rpm * 0.5, wanted.turbo.boost_bar) < 0.995 ? "It knocks: less compression or boost gives more torque." : "";
	esim_get_engine_info(sim, &info);
	view.build(wanted);
	before = settled;
	since_dyno = 0;
	read_dyno();
}

void StudioApp::read_dyno() {
	measuring = esim_dyno_busy(sim); // Asked first, or it could finish in between.
	float rpm[128], nm[128];
	const uint32_t count = esim_get_dyno(sim, rpm, nm, 128);
	measured.rpm.assign(rpm, rpm + count);
	measured.nm.assign(nm, nm + count);
	measured.hp.clear();
	for (uint32_t i = 0; i < count; i++)
		measured.hp.push_back(nm[i] * rpm[i] * PI / 30 / 745.7f);
	if (!measuring)
		settled = measured;
}

void StudioApp::event(const SDL_Event &event) {
	const bool typing = ImGui::GetIO().WantTextInput;
	if (event.type == SDL_CONTROLLERDEVICEADDED && !pad)
		pad = SDL_GameControllerOpen(event.cdevice.which);
	if (event.type == SDL_CONTROLLERDEVICEREMOVED && pad && event.cdevice.which == SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pad))) {
		SDL_GameControllerClose(pad);
		pad = nullptr;
	}
	auto shift = [&](int by) {
		if (automatic)
			hand_gear = esim_get_gear(sim);
		automatic = false;
		hand_gear = std::clamp(hand_gear + by, -1, info.forward_gears);
	};
	// The other gearbox goes on in the gear that is in.
	auto swap = [&] {
		automatic = !automatic;
		if (automatic)
			backwards = hand_gear < 0;
		else
			hand_gear = backwards ? -1 : std::max(esim_get_gear(sim), 1);
	};
	if (event.type == SDL_CONTROLLERBUTTONDOWN)
		switch (event.cbutton.button) {
			case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: shift(1); break;
			case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: shift(-1); break;
			case SDL_CONTROLLER_BUTTON_Y: swap(); break;
			case SDL_CONTROLLER_BUTTON_B: inside = !inside; break;
		}
	if (event.type == SDL_KEYDOWN && !event.key.repeat && !typing)
		switch (event.key.keysym.scancode) {
			case SDL_SCANCODE_E: shift(1); break;
			case SDL_SCANCODE_Q: shift(-1); break;
			case SDL_SCANCODE_F: swap(); break;
			case SDL_SCANCODE_I: turn_key(); break;
			case SDL_SCANCODE_C: inside = !inside; break;
			case SDL_SCANCODE_R: set_sound(sound == ESIM_SOUND_RECORDED ? ESIM_SOUND_REALISTIC : ESIM_SOUND_RECORDED); break;
			default: break;
		}
}

void StudioApp::turn_key() {
	// An engine that stalled by itself still has its key on, so then the key starts it again.
	starting = !ignition || (now.stalled && !starting);
	ignition = starting;
}

void StudioApp::drive(double seconds) {
	const Uint8 *keys = SDL_GetKeyboardState(nullptr);
	auto held = [&](int a, int b) { return !ImGui::GetIO().WantTextInput && (keys[a] || keys[b]) ? 1.0 : 0.0; };
	double up = std::max(held(SDL_SCANCODE_UP, SDL_SCANCODE_W), mouse_gas), down = std::max(held(SDL_SCANCODE_DOWN, SDL_SCANCODE_S), mouse_brake);
	bool hand = held(SDL_SCANCODE_SPACE, SDL_SCANCODE_SPACE) > 0 || mouse_hand, starter = held(SDL_SCANCODE_T, SDL_SCANCODE_T) > 0;
	if (pad) {
		up = std::max(up, SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERRIGHT) / 32767.0);
		down = std::max(down, SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_TRIGGERLEFT) / 32767.0);
		hand = hand || SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_A);
		starter = starter || SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_X);
	}
	if (fake_gas >= 0)
		up = fake_gas, down = fake_brake;
	const int wanted = automatic ? (backwards ? -1 : 1) : hand_gear;
	// Asked for the other way, it stops first.
	const bool turning_back = car.rolls_against(wanted);
	if (turning_back)
		up = 0, down = 1;
	// A key is all or nothing, but a foot takes a moment.
	const double quick = std::min(1.0, seconds * 14);
	gas += (up - gas) * quick, brake += (down - brake) * quick;

	esim_controls_t c{};
	c.throttle = float(gas);
	c.seat_blend = inside;
	c.gear = turning_back ? 0 : wanted;
	// In neutral the engine would take the brake for that of a dyno, and lose its revs.
	c.brake = c.gear ? float(brake) : 0;
	c.automatic = automatic;
	c.ignition_on = ignition;
	c.antilag = antilag;
	// The starter goes on by itself until the engine runs. The pedal starts it, too.
	starting = ignition && condition > 0 && now.stalled && (starting || gas > 0.3);
	c.starter = starter || starting;
	// In gear the wheels hold the engine and the starter can't turn it, so the clutch stays down until the gas.
	if (now.stalled && c.starter)
		clutch_down = true;
	else if (!now.stalled && gas > 0.05)
		clutch_down = false;
	c.clutch_pedal = clutch_down;
	c.handbrake = hand;
	c.condition = condition;
	c.extra_misfire = misfire;
	c.radiator_damage = radiator;
	for (double left = std::min(seconds, 0.1); left > 1e-6;) {
		const double step = std::min(left, 1 / 120.0);
		left -= step;
		c.car_speed_mps = float(car.speed);
		esim_set_controls(sim, &c);
		esim_step_physics(sim, float(step));
		esim_get_telemetry(sim, &now);
		car.roll(now.wheel_torque_nm, info.wheel_radius_m, brake, hand, step);
		esim_set_tyre_slip(sim, float(car.slip));
	}
	cylinder_count = esim_get_cylinders(sim, cylinders.data(), unsigned(cylinders.size()));
	view.learn(cylinders.data(), cylinder_count);
	view.condition = condition, view.coolant_c = now.coolant_c;
}

// --- Saved between runs

void StudioApp::save() const {
	const std::string path = settings_file();
	if (path.empty())
		return;
	std::ofstream file(path);
	// Until the engine of one's own is there another one plays, and that isn't what was chosen.
	file << nlohmann::json{ { "engine", restoring ? OWN : name }, { "plan", nlohmann::json::parse(to_json(plan)) }, { "built", ever_built ? nlohmann::json::parse(to_json(built_plan)) : nlohmann::json() }, { "parts", restoring ? kept : values }, { "sound", sound }, { "recordings", recordings }, { "place", place }, { "turbo", turbo }, { "screamer", screamer }, { "tyres", tyres }, { "gears", gears }, { "wind", wind }, { "inside", inside }, { "automatic", automatic }, { "volume", volume }, { "pace", pace }, { "view", view.shown }, { "theme", theme->key }, { "panels", panels } }.dump(1);
}

void StudioApp::load_saved() {
	std::ifstream file(settings_file());
	const nlohmann::json saved = nlohmann::json::parse(file, nullptr, false);
	if (!saved.is_object())
		return;
	try {
		for (const auto &[key, light] : saved.value("panels", panels))
			panels[key] = std::clamp(light, 0.0f, 1.0f);
		wear(saved.value("theme", theme->key));
		EngineSpec known;
		const std::string wanted = saved.value("engine", name);
		std::string why;
		if (saved.contains("plan"))
			from_json(saved["plan"].dump(), plan, why);
		put_right(plan);
		// Older ones built every change at once.
		if (saved.contains("built") ? saved["built"].is_object() && from_json(saved["built"].dump(), built_plan, why) : wanted == OWN)
			ever_built = true;
		if (ever_built && !saved.contains("built"))
			built_plan = plan;
		if (wanted == OWN)
			known = build(built_plan);
		else if (!find_preset(wanted, known))
			return;
		name = wanted;
		values = saved.value("parts", values);
		const std::vector<Slider> &all = sliders();
		if (values.size() != all.size())
			values.clear();
		for (size_t i = 0; i < values.size(); i++)
			if (all[i].fits(known))
				values[i] = std::clamp(values[i], all[i].low, std::max(all[i].high, all[i].of(known)));
		// Older ones could also save the sound of Gunkride, which is 0.
		sound = std::clamp(saved.value("sound", sound), int(ESIM_SOUND_REALISTIC), int(ESIM_SOUND_RECORDED));
		recordings = std::clamp(saved.value("recordings", recordings), 0.0f, 1.0f);
		place = std::clamp(saved.value("place", place), 0, 2);
		turbo = std::clamp(saved.value("turbo", turbo), 0.0f, 1.0f);
		screamer = std::clamp(saved.value("screamer", screamer), 0.0f, 1.0f);
		// They had one slider together before.
		tyres = std::clamp(saved.value("tyres", saved.value("car", tyres)), 0.0f, 1.0f);
		gears = std::clamp(saved.value("gears", saved.value("car", gears)), 0.0f, 1.0f);
		wind = std::clamp(saved.value("wind", wind), 0.0f, 1.0f);
		inside = saved.value("inside", inside);
		automatic = saved.value("automatic", automatic);
		volume = std::clamp(saved.value("volume", volume), 0.0f, 1.0f);
		pace = std::clamp(saved.value("pace", pace), 0.0f, 1.0f);
		view.shown = std::clamp(saved.value("view", view.shown), 0, 2);
	} catch (const nlohmann::json::exception &) {
		values.clear();
	}
}

// --- The window

void StudioApp::look_like_the_page() {
	ImGuiStyle &s = ImGui::GetStyle();
	s.WindowRounding = 12, s.FrameRounding = 7, s.GrabRounding = 7, s.PopupRounding = 8, s.TabRounding = 7, s.ScrollbarRounding = 8;
	s.WindowPadding = { 16, 14 }, s.FramePadding = { 12, 7 }, s.ItemSpacing = { 10, 5 }, s.GrabMinSize = 18;
	s.WindowBorderSize = s.FrameBorderSize = s.TabBorderSize = 0;
	s.PopupBorderSize = 1; // Or they run together with the panel under them.
	auto set = [&](ImGuiCol which, ImU32 colour, float light = 1) { s.Colors[which] = mix(colour, light); };
	set(ImGuiCol_Text, theme->ink), set(ImGuiCol_TextDisabled, theme->soft);
	set(ImGuiCol_WindowBg, theme->face), set(ImGuiCol_PopupBg, theme->box);
	const ImU32 field = theme->field, over = theme->over;
	set(ImGuiCol_FrameBg, field), set(ImGuiCol_FrameBgHovered, over), set(ImGuiCol_FrameBgActive, over);
	set(ImGuiCol_SliderGrab, theme->accent), set(ImGuiCol_SliderGrabActive, theme->accent, 0.8f), set(ImGuiCol_CheckMark, theme->accent);
	set(ImGuiCol_Button, field), set(ImGuiCol_ButtonHovered, over), set(ImGuiCol_ButtonActive, theme->steel);
	set(ImGuiCol_Header, field), set(ImGuiCol_HeaderHovered, over), set(ImGuiCol_HeaderActive, over);
	set(ImGuiCol_Tab, field), set(ImGuiCol_TabHovered, over), set(ImGuiCol_TabSelected, theme->steel);
	set(ImGuiCol_Border, theme->line), set(ImGuiCol_Separator, over), set(ImGuiCol_ScrollbarBg, theme->face), set(ImGuiCol_ScrollbarGrab, over);
	ImPlotStyle &p = ImPlot::GetStyle();
	p.LineWeight = 2.6f;
	p.PlotBorderSize = 0;
	p.Colors[ImPlotCol_FrameBg] = p.Colors[ImPlotCol_PlotBg] = ImVec4(0, 0, 0, 0);
	p.Colors[ImPlotCol_AxisText] = p.Colors[ImPlotCol_LegendText] = p.Colors[ImPlotCol_TitleText] = mix(theme->ink);
	p.Colors[ImPlotCol_AxisGrid] = mix(thin(theme->ink, 60));
	p.Colors[ImPlotCol_LegendBg] = mix(thin(theme->face, 210));
}

void StudioApp::wear(const std::string &key) {
	for (const Theme &each : themes())
		if (each.key == key) {
			const auto chosen = panels.find(key);
			worn = with_panels(each, chosen == panels.end() ? own_light(each) : chosen->second);
		}
	look_like_the_page();
}

void StudioApp::set_panels(float light) {
	panels[theme->key] = light;
	wear(std::string(theme->key));
}

ImVec4 StudioApp::ground() const { return mix(theme->ground); }

// A dot for each theme, in the corner over the engine, and how light its panels are.
void StudioApp::theme_dots(float right, float top) {
	const float one = 28;
	const ImVec2 size{ one * float(themes().size()), one + 22 };
	ImGui::SetNextWindowPos({ right - size.x, top });
	ImGui::SetNextWindowSize(size);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 0, 0 });
	ImGui::Begin("themes", nullptr, PANEL | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar);
	ImDrawList *draw = ImGui::GetWindowDrawList();
	const std::string now_worn = theme->key;
	float x = right - size.x;
	for (const Theme &each : themes()) {
		ImGui::SetCursorScreenPos({ x, top });
		if (ImGui::InvisibleButton(each.key.c_str(), { one, one })) {
			wear(each.key);
			save();
		}
		const bool on = each.key == now_worn;
		const ImVec2 middle{ x + one / 2, top + one / 2 };
		draw->AddCircleFilled(middle, 9, each.ground, 32);
		draw->AddCircle(middle, on ? 11.0f : 9.0f, on || ImGui::IsItemHovered() ? theme->bright : theme->pale, 32, on ? 2.5f : 1.0f);
		explain("theme", each.title.c_str());
		x += one;
	}
	const Theme &plain = *std::find_if(themes().begin(), themes().end(), [&](const Theme &each) { return each.key == theme->key; });
	const auto chosen = panels.find(plain.key);
	float light = chosen == panels.end() ? own_light(plain) : chosen->second;
	const ImVec2 from{ right - size.x + 5, top + one + 5 }, to{ right - 5, from.y + 12 };
	ImGui::SetCursorScreenPos({ from.x, from.y - 3 });
	ImGui::InvisibleButton("panels", { to.x - from.x, 18 });
	if (ImGui::IsItemActive()) {
		light = std::clamp((ImGui::GetIO().MousePos.x - from.x - 6) / (to.x - from.x - 12), 0.0f, 1.0f);
		set_panels(light);
	}
	if (ImGui::IsItemDeactivated())
		save();
	const bool held = ImGui::IsItemActive() || ImGui::IsItemHovered();
	const ImU32 dark_end = panel_end(plain, false), light_end = panel_end(plain, true);
	draw->AddRectFilledMultiColor(from, to, dark_end, light_end, light_end, dark_end);
	draw->AddRect(from, to, held ? theme->bright : theme->pale);
	const ImVec2 knob{ from.x + 6 + light * (to.x - from.x - 12), (from.y + to.y) / 2 };
	draw->AddCircleFilled(knob, 8, theme->bright, 32);
	draw->AddCircleFilled(knob, 6, theme->face, 32);
	char text[32];
	snprintf(text, sizeof text, "%.0f%% light", light * 100);
	explain("panels", text);
	ImGui::End();
	ImGui::PopStyleVar();
}

void StudioApp::frame(double seconds) {
	drive(seconds);
	work_on_plan();
	work_on_sounds();
	if (dirty && (since_change += seconds) > 0.15)
		tune();
	// A new curve comes when the dyno in the background is done.
	if ((since_dyno += seconds) > 0.5) {
		since_dyno = 0;
		read_dyno();
	}
	needle += (now.rpm - needle) * (1 - exp(-seconds * 25));

	const ImVec2 all = ImGui::GetIO().DisplaySize;
	const float gap = 12, low = std::clamp(all.y * 0.25f, 180.0f, 250.0f), left = std::clamp(all.x * 0.23f, 270.0f, 340.0f), right = std::clamp(all.x * 0.29f, 320.0f, 460.0f);
	const float high = all.y - low - gap * 3;
	side_panel({ gap, gap }, { left, high });
	plots({ all.x - right - gap, gap }, { right, high });
	dashboard({ gap, all.y - low - gap }, { all.x - gap * 2, low });
	const float x = left + gap * 2, w = all.x - left - right - gap * 4;
	// In a narrow window, such as on half of the screen, the buttons under the engine get a line of their own.
	const float buttons = 236;
	const bool narrow = w < 170 + 40 + 12 + buttons;
	const float strip = narrow ? 84 : 44;
	hole[0] = x / all.x, hole[1] = (low + gap * 2 + strip) / all.y, hole[2] = w / all.x, hole[3] = (high - strip) / all.y;

	// The slow motion of the engine, and the mouse that turns it.
	ImGui::SetNextWindowPos({ x, high + gap - strip });
	ImGui::SetNextWindowSize({ w, strip });
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 0, 6 });
	ImGui::Begin("slow", nullptr, PANEL | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar);
	view.slower = pace > 0.98f ? 1 : std::max(1.0, std::round(pow(300, 1 - pace) / 1.6));
	char text[64];
	snprintf(text, sizeof text, view.slower <= 1 ? "As fast as it really is" : "%.0f times slower", view.slower);
	ImGui::AlignTextToFramePadding();
	ImGui::PushStyleColor(ImGuiCol_Text, theme->bright);
	ImGui::TextUnformatted(text);
	ImGui::PopStyleColor();
	// All of the engine, without its near half, or only what moves.
	const char *shown[] = { "Whole", "Cut open", "Moving parts" };
	ImGui::SameLine(170);
	ImGui::SetNextItemWidth(std::max(40.0f, w - 170 - (narrow ? 0 : buttons + 12)));
	ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, { 0, 2 });
	ImGui::SliderFloat("##pace", &pace, 0, 1, "", ImGuiSliderFlags_NoInput | ImGuiSliderFlags_AlwaysClamp);
	ImGui::PopStyleVar();
	if (ImGui::IsItemDeactivatedAfterEdit())
		save();
	for (int i = 0; i < 3; i++) {
		if (i)
			ImGui::SameLine(0, 4);
		else if (narrow)
			ImGui::SetCursorPos({ std::max(0.0f, (w - buttons) / 2), 46 });
		else
			ImGui::SameLine(w - buttons);
		const bool on = view.shown == i;
		if (on) {
			ImGui::PushStyleColor(ImGuiCol_Button, theme->lit);
			ImGui::PushStyleColor(ImGuiCol_ButtonHovered, theme->lit);
			ImGui::PushStyleColor(ImGuiCol_Text, theme->lit_ink);
		}
		if (ImGui::Button(shown[i])) {
			view.shown = i;
			save();
		}
		if (on)
			ImGui::PopStyleColor(3);
	}
	ImGui::End();
	ImGui::PopStyleVar();
	theme_dots(x + w, gap);
	const ImGuiIO &io = ImGui::GetIO();
	const bool over = io.MousePos.x > x && io.MousePos.x < x + w && io.MousePos.y < high + gap - strip;
	if (!io.WantCaptureMouse && over) {
		if (ImGui::IsMouseDown(0))
			view.turn -= io.MouseDelta.x * 0.008, view.tilt = std::clamp(view.tilt + io.MouseDelta.y * 0.008, -0.5, 1.4);
		view.zoom_in = std::clamp(view.zoom_in * exp(io.MouseWheel * 0.12), 0.6, 4.0);
	}
}

void StudioApp::draw_engine(int width, int height) {
	view.draw(int(hole[0] * width), int(hole[1] * height), int(hole[2] * width), int(hole[3] * height), now.rpm, ImGui::GetIO().DeltaTime);
}

void StudioApp::side_panel(ImVec2 at, ImVec2 size) {
	ImGui::SetNextWindowPos(at);
	ImGui::SetNextWindowSize(size);
	ImGui::Begin("parts", nullptr, PANEL);
	ImGui::PushItemWidth(-FLT_MIN);
	auto title_of = [](const std::string &each) { return each == OWN ? "Your own engine" : preset_title(each); };
	if (ImGui::BeginCombo("##engine", title_of(name), ImGuiComboFlags_HeightLargest)) {
		std::vector<std::string> all = preset_names();
		all.insert(all.begin(), OWN);
		for (const std::string &each : all)
			if (ImGui::Selectable(title_of(each), each == name)) {
				if (each == OWN)
					ask_panel = 2;
				// Before the first one is built, there are only its choices.
				if (each != OWN || ever_built)
					choose(each);
				save();
			}
		ImGui::EndCombo();
	}
	ImGui::PushTextWrapPos();
	ImGui::TextDisabled("%s", built.about.c_str());
	ImGui::PopTextWrapPos();
	if (!trouble.empty()) {
		ImGui::PushStyleColor(ImGuiCol_Text, theme->red);
		ImGui::TextWrapped("%s", trouble.c_str());
		ImGui::PopStyleColor();
	}
	if (ImGui::BeginTabBar("side")) {
		int number = 0;
		auto tab = [&](const char *title, void (StudioApp::*show)()) {
			const bool asked = ask_panel == number++;
			if (!ImGui::BeginTabItem(title, nullptr, asked ? ImGuiTabItemFlags_SetSelected : 0))
				return;
			if (asked)
				ask_panel = -1;
			ImGui::BeginChild("inside", { 0, 0 });
			ImGui::PushItemWidth(-FLT_MIN);
			(this->*show)();
			ImGui::PopItemWidth();
			ImGui::EndChild();
			ImGui::EndTabItem();
		};
		tab("Sound", &StudioApp::sound_tab);
		tab("Parts", &StudioApp::parts_tab);
		tab("Build", &StudioApp::build_tab);
		tab("Health", &StudioApp::health_tab);
		ImGui::EndTabBar();
	}
	ImGui::PopItemWidth();
	ImGui::End();
}

void StudioApp::sound_tab() {
	auto title = [](int which) { return which == ESIM_SOUND_RECORDED ? "With real recordings" : "Realistic sound"; };
	if (ImGui::BeginCombo("##which sound", title(sound))) {
		for (int i : { ESIM_SOUND_REALISTIC, ESIM_SOUND_RECORDED })
			if (ImGui::Selectable(title(i), i == sound)) {
				set_sound(i);
				save();
			}
		ImGui::EndCombo();
	}
	explain("sound");
	auto share = [&](const char *title, const char *key, float &value) {
		float percent = value * 100;
		const bool moved = slim_slider(title, key, percent, 0, 100, "%.0f%%");
		if (moved)
			value = percent / 100;
		if (ImGui::IsItemDeactivatedAfterEdit())
			save();
		return moved;
	};
	static const char *const PLACES[] = { "On a street", "In a parking garage", "In a tunnel" };
	if (sound == ESIM_SOUND_RECORDED && ImGui::BeginCombo("##place", PLACES[place])) {
		for (int i = 0; i < 3; i++)
			if (ImGui::Selectable(PLACES[i], i == place)) {
				place = i;
				esim_set_place(sim, esim_place_t(place));
				save();
			}
		ImGui::EndCombo();
	} else if (sound == ESIM_SOUND_RECORDED) {
		explain("place");
	}
	if (sound == ESIM_SOUND_RECORDED && share("Real recordings", "recordings", recordings))
		esim_set_recordings(sim, recordings);
	if (built.turbo.boost_bar > 0 && share(built.turbo.kind == Charger::Turbo ? "Turbo sound" : "Supercharger sound", built.turbo.kind == Charger::Turbo ? "turbo" : "charger", turbo))
		esim_set_turbo_sound(sim, turbo);
	if (built.turbo.boost_bar > 0 && built.turbo.kind == Charger::Turbo && share("Screamer pipe", "screamer", screamer))
		esim_set_screamer(sim, screamer);
	if (share("Tyres", "tyres", tyres))
		esim_set_tyre_sound(sim, tyres);
	if (share("Gears", "gears", gears))
		esim_set_gear_sound(sim, gears);
	if (share("Wind", "wind", wind))
		esim_set_wind_sound(sim, wind);
	if (share("Volume", "volume", volume))
		audio.volume = volume;
	if (ImGui::Checkbox("In the car", &inside))
		save();
	ImGui::Spacing();
	sounds_button();
}

// For games: this engine as it sounds now, in a zip file.
void StudioApp::sounds_button() {
	char text[64] = "Download sounds###sounds";
	if (packing.valid())
		snprintf(text, sizeof text, "Making the sounds: %d%%###sounds", 100 * pack_work->done / std::max(int(pack_work->all), 1));
	ImGui::BeginDisabled(packing.valid());
	if (ImGui::Button(text, { -FLT_MIN, 0 }))
		save_sounds();
	ImGui::EndDisabled();
	explain("download");
	if (!pack_trouble.empty())
		ImGui::TextWrapped("%s", pack_trouble.c_str());
	if (packed.empty())
		return;
	ImGui::PushStyleColor(ImGuiCol_Text, theme->soft);
	ImGui::TextWrapped("Saved: %s", packed.c_str());
	ImGui::PopStyleColor();
	explain_text("README.txt in it says how to use the sounds. When there is a CREDITS.txt too, a game has to name those people.");
	if (ImGui::Button("Open its folder", { -FLT_MIN, 0 }))
		open_folder_of(packed);
}

void StudioApp::parts_tab() {
	bool changed = false;
	for (size_t i = 0; i < sliders().size(); i++) {
		const Slider &s = sliders()[i];
		// Boost and compression of an engine of one's own are in its plan.
		if (!s.fits(built) || (name == OWN && i < 2))
			continue;
		float v = float(values[i] * s.scale);
		ImGui::PushID(int(i));
		if (slim_slider(built.block.rotors > 0 && s.rotary ? s.rotary : s.name, s.about, v, float(s.low * s.scale), float(std::max(s.high, s.of(built)) * s.scale), s.format)) {
			values[i] = v / s.scale;
			dirty = true;
			since_change = 0;
		}
		if (ImGui::IsItemDeactivatedAfterEdit())
			save();
		ImGui::PopID();
		changed = changed || std::fabs(values[i] - s.of(built)) > 1e-6;
	}
	ImGui::BeginDisabled(!changed);
	if (ImGui::Button("As it was built", { -FLT_MIN, 0 })) {
		for (size_t i = 0; i < values.size(); i++)
			values[i] = sliders()[i].of(built);
		tune();
		save();
	}
	ImGui::EndDisabled();
	if (ImGui::Button("Copy as engine file", { -FLT_MIN, 0 }))
		SDL_SetClipboardText(to_json(with_parts(built, values)).c_str());
	explain_text("Paste it into a .json file. Godot, Unreal and ngen_cli can load that.");
}

void StudioApp::build_tab() {
	ImGui::BeginChild("choices", { 0, std::max(ImGui::GetContentRegionAvail().y - build_foot, 60.0f) });
	ImGui::PushItemWidth(-FLT_MIN);
	bool done = false;
	auto pick = [&](const char *title, const char *key, int now_, std::initializer_list<const char *> all) {
		int chosen = now_;
		if (ImGui::BeginCombo(title, *(all.begin() + now_), ImGuiComboFlags_HeightLargest)) {
			int i = 0;
			for (const char *each : all) {
				if (ImGui::Selectable(each, i == now_) && i != now_)
					chosen = i, done = true;
				i++;
			}
			ImGui::EndCombo();
		} else {
			explain(key);
		}
		return chosen;
	};
	auto number = [&](const char *title, const char *key, double &value, double low, double high, const char *format, double scale = 1) {
		float v = float(value * scale);
		if (slim_slider(title, key, v, float(low * scale), float(high * scale), format))
			value = v / scale;
		done = done || ImGui::IsItemDeactivatedAfterEdit();
	};
	// In the order that people look for them, which isn't the one of their numbers.
	constexpr Rows SHAPES[] = { Rows::Inline, Rows::V45, Rows::V60, Rows::V72, Rows::V90, Rows::Narrow, Rows::W, Rows::Flat, Rows::Star, Rows::Rotary };
	plan.shape = SHAPES[pick("##shape", "plan_shape", int(std::find(std::begin(SHAPES), std::end(SHAPES), plan.shape) - std::begin(SHAPES)),
		{ "In one row", "V of 45 degrees", "V of 60 degrees", "V of 72 degrees", "V of 90 degrees", "VR: a very narrow V", "W: two narrow Vs", "Flat", "Radial: a star", "Rotary (Wankel)" })];
	put_right(plan);
	const bool rotary = plan.shape == Rows::Rotary;
	int &amount = rotary ? plan.rotors : plan.cylinders;
	auto amount_text = [&](int each) { return std::to_string(each) + (rotary ? " rotor" : " cylinder") + (each > 1 ? "s" : ""); };
	if (ImGui::BeginCombo("##count", amount_text(amount).c_str())) {
		for (int each : counts_of(plan))
			if (ImGui::Selectable(amount_text(each).c_str(), each == amount) && each != amount)
				amount = each, done = true;
		ImGui::EndCombo();
	} else {
		explain(rotary ? "plan_rotors" : "plan_cylinders");
	}
	if (rotary) {
		plan.ports = Ports(pick("##ports", "plan_ports", int(plan.ports), { "Side ports: calm", "Bridge ports: lumpy idle", "Peripheral ports: racing" }));
	} else {
		const Fuel before = plan.fuel;
		plan.fuel = Fuel(pick("##fuel", "plan_fuel", int(plan.fuel), { "Petrol", "Diesel" }));
		if (plan.fuel != before)
			plan.compression = plan.fuel == Fuel::Diesel ? 17 : 9.5;
	}
	if (can_two_stroke(plan.shape))
		plan.strokes = pick("##strokes", "plan_strokes", plan.strokes == 2, { "Four stroke: fires every second turn", "Two stroke: fires every turn" }) ? 2 : 4;
	const bool ported = plan.strokes == 2 && plan.fuel == Fuel::Petrol;
	if (plan.shape == Rows::V90 && plan.cylinders == 8 && plan.strokes == 4)
		plan.cross_plane = pick("##crank", "plan_cross_plane", plan.cross_plane, { "Flat crank: screams", "Cross crank: burbles" });
	put_right(plan);
	static const char *const FEEDS[] = { "Turbo", "One throttle and an air box", "A trumpet for each cylinder", "Roots supercharger", "Screw supercharger", "Centrifugal supercharger" };
	if (ImGui::BeginCombo("##feed", FEEDS[int(plan.breathing)], ImGuiComboFlags_HeightLargest)) {
		for (Feed each : feeds_of(plan))
			if (ImGui::Selectable(FEEDS[int(each)], each == plan.breathing) && each != plan.breathing)
				plan.breathing = each, done = true;
		ImGui::EndCombo();
	} else {
		explain("plan_breathing");
	}
	if (ported && plan.breathing != Feed::Turbo)
		plan.chambers = pick("##chambers", "plan_chambers", plan.chambers, { "Plain exhaust pipes", "Expansion chambers" });
	const bool chambers = has_chambers(plan);
	if (boosted(plan.breathing))
		number("Boost", plan.breathing == Feed::Centrifugal ? "plan_boost_centrifugal" : plan.breathing != Feed::Turbo ? "plan_boost_belt" : "plan_boost_turbo", plan.boost_bar, 0.2, 2, "%.2f bar");
	if (plan.breathing == Feed::Turbo) {
		if (can_split_turbo(plan))
			plan.turbo = Turbos(pick("##turbos", "plan_turbo", int(plan.turbo), { "One turbo that fits", "A small turbo", "A big turbo", "Twin turbo", "Twin scroll turbo" }));
		else
			plan.turbo = Turbos(pick("##turbos", "plan_turbo", std::min(int(plan.turbo), 2), { "One turbo that fits", "A small turbo", "A big turbo" }));
		plan.valve = Vent(1 + pick("##valve", "plan_valve", int(plan.valve) - 1, { "Blow-off valve: open", "Blow-off valve: recirculating", "No blow-off valve: flutters" }));
	}
	if (rotary) {
		number("Rotor width", "plan_rotor_width_mm", plan.rotor_width_mm, 50, 100, "%.0f mm");
	} else {
		number("Bore", "plan_bore_mm", plan.bore_mm, 40, 140, "%.0f mm");
		number("Stroke", "plan_stroke_mm", plan.stroke_mm, 35, 150, "%.0f mm");
	}
	put_right(plan);
	const Range revs = revs_of(plan), squeezed = compression_of(plan);
	number("Most revs", rotary ? "plan_redline_rotary" : "plan_redline_rpm", plan.redline_rpm, revs.low, revs.high, "%.0f rpm");
	number("Compression", plan.fuel == Fuel::Diesel ? "plan_compression_diesel" : "plan_compression", plan.compression, squeezed.low, squeezed.high, "%.1f : 1");
	number("Intake pipes", "plan_intake_cm", plan.intake_cm, 5, 80, "%.0f cm");
	if (chambers)
		number("Chambers made for", "plan_tuned", plan.tuned, 0.5, 1.1, "%.0f%%", 100);
	else
		number("Headers", "plan_header_cm", plan.header_cm, 10, 120, "%.0f cm");
	if (rotary ? plan.rotors > 1 : !chambers || plan.cylinders > 1)
		number("Uneven headers", "plan_uneven", plan.uneven, 0, 1, "%.0f%%", 100);
	number("Header width", "plan_header_width", plan.header_width, 0.5, 2, "%.0f%%", 100);
	number("Exhaust", "plan_tail_m", plan.tail_m, 0.3, 4, "%.1f m");
	number("Exhaust width", "plan_tail_width", plan.tail_width, 0.4, 2, "%.0f%%", 100);
	if (two_sided(plan.shape) && !chambers && ImGui::Checkbox("Two exhausts", &plan.two_exhausts))
		done = true;
	if (two_sided(plan.shape) && !chambers)
		explain("plan_two_exhausts");
	ImGui::PopItemWidth();
	ImGui::EndChild();
	if (done)
		save();

	// Nothing above changes the engine that runs. This does.
	const float foot = ImGui::GetCursorPosY();
	EnginePlan drawn = plan;
	ImGui::TextDisabled("%s", build(drawn).about.c_str());
	const bool same = name == OWN && ever_built && to_json(plan) == to_json(built_plan);
	ImGui::BeginDisabled(building() || same);
	ImGui::PushStyleColor(ImGuiCol_Button, GO);
	ImGui::PushStyleColor(ImGuiCol_ButtonHovered, IM_COL32(255, 210, 60, 255));
	ImGui::PushStyleColor(ImGuiCol_Text, DARK);
	ImGui::PushFont(big);
	if (ImGui::Button(building() ? "Building...###build" : same ? "Built###build" : "BUILD###build", { -FLT_MIN, 52 })) {
		build_plan(plan);
		save();
	}
	ImGui::PopFont();
	ImGui::PopStyleColor(3);
	ImGui::EndDisabled();
	// Another engine has this button in the Sound tab.
	if (name == OWN)
		sounds_button();
	build_foot = ImGui::GetCursorPosY() - foot + ImGui::GetStyle().ItemSpacing.y;
}

void StudioApp::health_tab() {
	auto share = [&](const char *title, const char *key, float &value, float low) {
		float percent = value * 100;
		if (slim_slider(title, key, percent, low, 100, "%.0f%%"))
			value = percent / 100;
	};
	share("Condition", "condition", condition, 5);
	share("Misfires", "misfire", misfire, 0);
	share("Broken radiator", "radiator", radiator, 0);
	if (ImGui::Button("Repair", { -FLT_MIN, 0 }))
		condition = 1, misfire = radiator = 0;
	if (ImGui::Button("Start again from cold", { -FLT_MIN, 0 })) {
		esim_reset_state(sim, 1);
		car.speed = 0;
	}
	explain_text("Parked and cooled down. It warms up while you drive.");
	ImGui::TextDisabled("Coolant %.0f °C", now.coolant_c);
	explain("coolant");
	ImGui::TextDisabled("Oil %.0f °C", now.oil_c);
	explain("oil");
	if (now.coolant_c > 112) {
		ImGui::PushStyleColor(ImGuiCol_Text, theme->red);
		ImGui::TextUnformatted("Too hot: it loses power.");
		ImGui::PopStyleColor();
	}
}

void StudioApp::plots(ImVec2 at, ImVec2 size) {
	ImGui::SetNextWindowPos(at);
	ImGui::SetNextWindowSize(size);
	ImGui::Begin("plots", nullptr, PANEL | ImGuiWindowFlags_NoScrollbar);
	auto tab = [&](const char *title, int number) {
		const bool open = ImGui::BeginTabItem(title, nullptr, ask_plot == number ? ImGuiTabItemFlags_SetSelected : 0);
		if (open && ask_plot == number)
			ask_plot = -1;
		return open;
	};
	const ImPlotFlags still = ImPlotFlags_NoMenus | ImPlotFlags_NoBoxSelect | ImPlotFlags_NoMouseText | ImPlotFlags_NoInputs;
	if (ImGui::BeginTabBar("which")) {
		if (tab("Dyno", 0)) {
			auto best = [](const std::vector<float> &of) { return of.empty() ? size_t(0) : size_t(std::max_element(of.begin(), of.end()) - of.begin()); };
			const bool changed = !before.rpm.empty() && before.nm != measured.nm;
			if (!measured.rpm.empty()) {
				const size_t nm = best(measured.nm), hp = best(measured.hp);
				ImGui::PushFont(big);
				ImGui::Text("%.0f hp", measured.hp[hp]);
				ImGui::PopFont();
				ImGui::SameLine();
				ImGui::TextDisabled("at %.0f rpm  (?)", measured.rpm[hp]);
				explain("peak_power");
				ImGui::PushFont(big);
				ImGui::Text("%.0f Nm", measured.nm[nm]);
				ImGui::PopFont();
				ImGui::SameLine();
				ImGui::TextDisabled("at %.0f rpm  (?)", measured.rpm[nm]);
				explain("peak_torque");
				caption(measuring ? "Measuring the new engine..." : changed ? "Dashed is before the last change" : "Full gas at each number of revs", "dyno");
			}
			if (!measured.rpm.empty() && ImPlot::BeginPlot("##dyno", { -1, -1 }, still)) {
				double top = 0, last = measured.rpm.back();
				if (changed)
					last = std::max(last, double(before.rpm.back()));
				for (const Curve *c : { &measured, &before })
					for (size_t i = 0; i < c->nm.size(); i++)
						top = std::max({ top, double(c->nm[i]), double(c->hp[i]) });
				ImPlot::SetupAxes("rpm", nullptr);
				ImPlot::SetupAxesLimits(0, last * 1.03, 0, top * 1.12, ImPlotCond_Always);
				ImPlot::SetupLegend(ImPlotLocation_NorthWest);
				auto line = [&](const char *title, const Curve &c, const std::vector<float> &what, ImU32 colour, float weight, bool dashed = false) {
					ImPlot::SetNextLineStyle(mix(colour), weight);
					// Bent through the points, so that it shows no corners that the engine doesn't have.
					constexpr size_t BITS = 8;
					std::vector<float> x, y;
					for (size_t i = 0; i + 1 < c.rpm.size(); i++)
						for (size_t k = 0; k < BITS; k++) {
							x.push_back(c.rpm[i] + (c.rpm[i + 1] - c.rpm[i]) * float(k) / BITS);
							y.push_back(float(ngen::even_line([&](size_t n) { return double(c.rpm[n]); }, [&](size_t n) { return double(what[n]); }, c.rpm.size(), i, x.back())));
						}
					if (!c.rpm.empty())
						x.push_back(c.rpm.back()), y.push_back(what.back());
					if (!dashed) {
						ImPlot::PlotLine(title, x.data(), y.data(), int(x.size()));
						return;
					}
					// ImPlot draws no dashes, so they are cut here, all as long on the screen.
					constexpr float DASH = 7, ROOM = 5;
					std::vector<double> ex, ey;
					float gone = 0;
					for (size_t i = 0; i + 1 < x.size(); i++) {
						const ImVec2 a = ImPlot::PlotToPixels(x[i], y[i]), b = ImPlot::PlotToPixels(x[i + 1], y[i + 1]);
						const float far = std::hypot(b.x - a.x, b.y - a.y);
						for (float at = 0; at < far;) {
							const float in = std::fmod(gone + at, DASH + ROOM);
							const float next = std::min(far, at + std::max(0.01f, (in < DASH ? DASH : DASH + ROOM) - in));
							if (in < DASH)
								for (const float end : { at / far, next / far })
									ex.push_back(x[i] + (x[i + 1] - x[i]) * end), ey.push_back(y[i] + (y[i + 1] - y[i]) * end);
							at = next;
						}
						gone += far;
					}
					ImPlot::PlotLine(title, ex.data(), ey.data(), int(ex.size()), ImPlotLineFlags_Segments);
				};
				if (changed) {
					line("##was nm", before, before.nm, thin(theme->accent, 170), 2, true);
					line("##was hp", before, before.hp, thin(theme->ink, 150), 2, true);
				}
				line("Torque, Nm", measured, measured.nm, theme->accent, 3);
				line("Power, hp", measured, measured.hp, theme->ink, 3);
				if (now.rpm > 100) {
					const double here = now.rpm;
					ImPlot::SetNextLineStyle(mix(GO), 2);
					ImPlot::PlotInfLines("##now", &here, 1);
				}
				ImPlot::EndPlot();
			}
			ImGui::EndTabItem();
		}
		if (tab("Cylinder", 1)) {
			pressure_plots(still);
			ImGui::EndTabItem();
		}
		if (tab("Sound", 2)) {
			sound_plots(still);
			ImGui::EndTabItem();
		}
		if (tab("Pipes", 3)) {
			pipes_plot();
			ImGui::EndTabItem();
		}
		ImGui::EndTabBar();
	}
	ImGui::End();
}

void StudioApp::pressure_plots(int flags) {
	const float half = (ImGui::GetContentRegionAvail().y - ImGui::GetTextLineHeightWithSpacing() * 2) / 2;
	const float top = std::max(20.0f, *std::max_element(view.trace.begin(), view.trace.end()) / 1e5f * 1.12f);
	caption(built.block.rotors > 0 ? "Pressure on one side of a rotor, over three turns of the shaft" : built.block.two_stroke ? "Pressure in one cylinder, over one turn of the crank" : "Pressure in one cylinder, over two turns of the crank", "pressure");
	if (ImPlot::BeginPlot("##pressure", { -1, half }, flags)) {
		// A two stroke is back where it was after one turn, and there is nothing in the rest.
		const int spots = int(built.cycle() / 4);
		std::array<float, 180> degrees, bars;
		for (int i = 0; i < spots; i++) {
			// Starts half a turn before the bang, so that it stands in the picture.
			degrees[size_t(i)] = float(i * 4 - 180);
			bars[size_t(i)] = view.trace[size_t((i + spots - 45) % spots)] / 1e5f;
		}
		ImPlot::SetupAxes("degrees after the spark plug's top", "bar");
		ImPlot::SetupAxesLimits(-180, built.cycle() - 180, 0, top, ImPlotCond_Always);
		ImPlot::SetNextFillStyle(mix(theme->accent), 0.25f);
		ImPlot::PlotShaded("##fill", degrees.data(), bars.data(), spots);
		ImPlot::SetNextLineStyle(mix(theme->accent), 3);
		ImPlot::PlotLine("##line", degrees.data(), bars.data(), spots);
		ImPlot::EndPlot();
	}
	caption("The same against the room above the piston: what is inside the loop is work", "work");
	if (ImPlot::BeginPlot("##work", { -1, half }, flags)) {
		const BlockSpec &b = built.block;
		const double r = b.stroke / 2, rod = b.stroke * b.rod_ratio, area = PI / 4 * b.bore * b.bore;
		const double compression = std::max(with_parts(built, values).block.compression, 2.0), least = area * b.stroke / (compression - 1);
		std::array<float, 181> room, bars;
		const int spots = int(built.cycle() / 4);
		for (int i = 0; i <= spots; i++) {
			const double a = i * 4 * PI / 180;
			room[size_t(i)] = float((least + area * (r * (1 - cos(a)) + rod - sqrt(rod * rod - r * r * sin(a) * sin(a)))) * 1e6);
			bars[size_t(i)] = view.trace[size_t(i % spots)] / 1e5f;
		}
		ImPlot::SetupAxes("cubic centimetres", "bar");
		ImPlot::SetupAxesLimits(0, (least + area * b.stroke) * 1.04e6, 0, top, ImPlotCond_Always);
		ImPlot::SetNextLineStyle(mix(theme->ink), 2.5f);
		ImPlot::PlotLine("##loop", room.data(), bars.data(), spots + 1);
		ImPlot::EndPlot();
	}
}

void StudioApp::sound_plots(int flags) {
	const float half = (ImGui::GetContentRegionAvail().y - ImGui::GetTextLineHeightWithSpacing() * 2) / 2;
	audio.look(wave);
	caption("What the speakers get, 21 milliseconds of it", "wave");
	if (ImPlot::BeginPlot("##sound", { -1, half }, flags)) {
		ImPlot::SetupAxes(nullptr, nullptr, ImPlotAxisFlags_NoDecorations, ImPlotAxisFlags_NoTickLabels);
		ImPlot::SetupAxesLimits(0, 1024, -1, 1, ImPlotCond_Always);
		ImPlot::SetNextLineStyle(mix(theme->accent), 2);
		ImPlot::PlotLine("##wave", wave.data() + AudioWorker::SEEN - 1024, 1024);
		ImPlot::EndPlot();
	}
	caption("How loud each pitch is in it, from low to high", "pitches");
	// A plain fast Fourier transform of all that is kept.
	constexpr size_t SIZE = AudioWorker::SEEN;
	static std::array<std::complex<float>, SIZE> f;
	for (size_t i = 0, j = 0; i < SIZE; i++) {
		f[j] = wave[i] * (0.5f - 0.5f * cosf(2 * PI * float(i) / float(SIZE)));
		size_t bit = SIZE / 2;
		for (; j & bit; bit /= 2)
			j ^= bit;
		j ^= bit;
	}
	for (size_t wide = 1; wide < SIZE; wide *= 2)
		for (size_t k = 0; k < wide; k++) {
			const std::complex<float> turn = std::polar(1.0f, -PI * float(k) / float(wide));
			for (size_t i = k; i < SIZE; i += 2 * wide) {
				const std::complex<float> other = f[i + wide] * turn;
				f[i + wide] = f[i] - other;
				f[i] += other;
			}
		}
	std::array<float, 160> hz;
	for (size_t i = 0; i < hz.size(); i++) {
		const auto at = [](double place) { return 20 * pow(800, place / 160); }; // 20 to 16000 Hz.
		hz[i] = float(at(double(i) + 0.5));
		const size_t from = size_t(at(double(i)) * SIZE / AudioWorker::RATE), to = std::max(from + 1, size_t(at(double(i) + 1) * SIZE / AudioWorker::RATE));
		float most = 0;
		for (size_t k = from; k < to; k++)
			most = std::max(most, std::abs(f[k]));
		const float db = 20 * log10f(most * 4 / SIZE + 1e-5f);
		spectrum[i] = std::max(db, spectrum[i] - 1.5f); // Falls slowly, so that the eye can follow.
	}
	if (ImPlot::BeginPlot("##spectrum", { -1, half }, flags)) {
		ImPlot::SetupAxes("Hz", "dB");
		ImPlot::SetupAxisScale(ImAxis_X1, ImPlotScale_Log10);
		ImPlot::SetupAxesLimits(20, 16000, -90, 0, ImPlotCond_Always);
		ImPlot::SetNextFillStyle(mix(theme->accent), 0.3f);
		ImPlot::PlotShaded("##under", hz.data(), spectrum.data(), int(hz.size()), -90);
		ImPlot::SetNextLineStyle(mix(theme->accent), 2);
		ImPlot::PlotLine("##line", hz.data(), spectrum.data(), int(hz.size()));
		ImPlot::EndPlot();
	}
}

// Every pipe of the engine as a strip, with the pressure waves that run through it right now.
void StudioApp::pipes_plot() {
	std::array<esim_pipe_summary_t, 64> pipes;
	const unsigned count = esim_get_pipe_summaries(sim, pipes.data(), unsigned(pipes.size()));
	caption("Red is more pressure than the air outside, blue less", "pipes");
	const ImVec2 at = ImGui::GetCursorScreenPos(), room = ImGui::GetContentRegionAvail();
	if (!count)
		return;
	float longest = 0;
	for (unsigned i = 0; i < count; i++)
		longest = std::max(longest, pipes[i].length_m);
	ImDrawList *draw = ImGui::GetWindowDrawList();
	const float tall = std::min(room.y / float(count), 34.0f), words = 78, wide = room.x - words;
	float swing = 0.02f;
	std::array<float, 256> pressure;
	for (unsigned i = 0; i < count; i++) {
		const esim_pipe_summary_t &p = pipes[i];
		const unsigned cells = esim_get_pipe_cells(sim, i, pressure.data(), nullptr, unsigned(pressure.size()));
		char label[32];
		const bool in = p.end_a_kind == 'i' || p.end_b_kind == 'i', header = p.end_a_kind == 'e' || p.end_b_kind == 'e', open = p.end_a_kind == 'o' || p.end_b_kind == 'o';
		if (in || header)
			snprintf(label, sizeof label, in ? "Intake %d" : "Header %d", (p.end_a_kind == (in ? 'i' : 'e') ? p.end_a_index : p.end_b_index) + 1);
		else
			snprintf(label, sizeof label, open ? "To the air" : "Pipe");
		const float y = at.y + float(i) * tall, high = std::max(tall - 5, 3.0f);
		if (tall >= 11)
			draw->AddText(normal, std::min(tall, 16.0f), { at.x, y + (high - std::min(tall, 16.0f)) / 2 }, theme->soft, label);
		// Short pipes stay long enough to see something.
		const float along = wide * (0.25f + 0.75f * p.length_m / longest), one = along / float(std::max(cells, 1u));
		for (unsigned k = 0; k < cells; k++) {
			const float bar = pressure[k] / 1e5f - 1;
			swing = std::max(swing, std::fabs(bar));
			const float share = std::clamp(bar / pipe_swing, -1.0f, 1.0f), strong = std::sqrt(std::fabs(share));
			const ImVec4 to = mix(share > 0 ? IM_COL32(204, 38, 28, 255) : IM_COL32(38, 92, 190, 255)), from = mix(theme->field);
			draw->AddRectFilled({ at.x + words + one * float(k), y }, { at.x + words + one * float(k + 1) + 0.6f, y + high },
				ImGui::ColorConvertFloat4ToU32({ from.x + (to.x - from.x) * strong, from.y + (to.y - from.y) * strong, from.z + (to.z - from.z) * strong, 1 }));
		}
	}
	pipe_swing += (swing - pipe_swing) * 0.05f;
}

void StudioApp::gauge(ImVec2 m, float r) {
	ImDrawList *draw = ImGui::GetWindowDrawList();
	const float step = info.redline_rpm > 11000 ? 2000.0f : info.redline_rpm < 3500 ? 500.0f : 1000.0f, most = ceilf(info.redline_rpm * 1.12f / step) * step;
	auto angle = [&](double rpm) { return float(0.75 * PI + 1.5 * PI * std::clamp(rpm / most, 0.0, 1.0)); };
	auto at = [&](float a, float distance) { return ImVec2(m.x + cosf(a) * distance, m.y + sinf(a) * distance); };
	draw->AddCircleFilled(m, r, theme->ink, 64);
	draw->AddCircleFilled(m, r - 3, theme->face, 64);
	draw->PathArcTo(m, r - 10, angle(info.redline_rpm), angle(most), 32);
	draw->PathStroke(theme->red, 0, 9);
	const int marks = int(most / step + 0.5f), every = marks > 12 ? 2 : 1;
	for (int i = 0; i <= marks; i++) {
		const float a = angle(i * step);
		draw->AddLine(at(a, r - 5), at(a, r - (i % every ? 13 : 19)), theme->ink, 3);
		char text[16];
		snprintf(text, sizeof text, "%g", i * step / 1000);
		if (i % every == 0)
			middle_text(draw, big, r * 0.17f, at(a, r - 34), theme->ink, text);
	}
	// While it brakes to go the other way, the gear that was asked for.
	const int wanted = automatic ? (backwards ? -1 : 1) : hand_gear, gear = car.rolls_against(wanted) ? wanted : esim_get_gear(sim);
	char text[32];
	snprintf(text, sizeof text, gear < 0 ? "R" : gear == 0 ? "N" : automatic ? "D%d" : "%d", gear);
	middle_text(draw, big, r * 0.36f, { m.x, m.y + r * 0.36f }, theme->ink, text);
	snprintf(text, sizeof text, "%.0f km/h", std::round(car.speed * 3.6) + 0.0); // No -0.
	middle_text(draw, big, r * 0.17f, { m.x, m.y + r * 0.65f }, theme->ink, text);
	const float a = angle(needle);
	draw->AddLine(at(a + PI, r * 0.16f), at(a, r - 16), theme->red, 5);
	draw->AddCircleFilled(m, r * 0.1f, theme->ink, 32);
}

bool StudioApp::pedal(const char *title, ImVec2 size, double &pressed, unsigned colour) {
	const ImVec2 at = ImGui::GetCursorScreenPos();
	ImGui::InvisibleButton(title, size);
	const bool held = ImGui::IsItemActive();
	// The higher up it is held, the more it does.
	pressed = held ? std::clamp(1.15 - (ImGui::GetIO().MousePos.y - at.y) / size.y, 0.15, 1.0) : 0;
	ImDrawList *draw = ImGui::GetWindowDrawList();
	const ImVec2 end{ at.x + size.x, at.y + size.y };
	const float share = float(colour == GO ? gas : brake);
	draw->AddRectFilled(at, end, theme->pedal, 12);
	if (share > 0.02f) {
		draw->PushClipRect({ at.x, end.y - size.y * share }, end, true);
		draw->AddRectFilled(at, end, colour, 12);
		draw->PopClipRect();
	}
	for (float y = at.y + 14; y < end.y - 8; y += 18)
		draw->AddRectFilled({ at.x, y }, { end.x, y + 4 }, IM_COL32(0, 0, 0, 26));
	middle_text(draw, big, 22, { at.x + size.x / 2, end.y - 24 }, DARK, title);
	return held;
}

void StudioApp::dashboard(ImVec2 at, ImVec2 size) {
	ImGui::SetNextWindowPos(at);
	ImGui::SetNextWindowSize(size);
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 0, 0 });
	ImGui::Begin("dashboard", nullptr, PANEL | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar);
	ImDrawList *draw = ImGui::GetWindowDrawList();
	const float r = size.y / 2, foot = std::clamp(size.x * 0.13f, 110.0f, 180.0f);
	gauge({ at.x + size.x / 2, at.y + r }, r);
	// The first one that the mouse is over gets it, so the small ones on the dial come before the dial.
	const float cx = at.x + size.x / 2, cy = at.y + r;
	char text[32];
	auto spot_for = [&](const char *key, ImVec2 from, ImVec2 to, const char *value) {
		ImGui::SetCursorScreenPos(from);
		ImGui::InvisibleButton(key, { to.x - from.x, to.y - from.y });
		explain(key, value);
	};
	spot_for("gear", { cx - r * 0.25f, cy + r * 0.2f }, { cx + r * 0.25f, cy + r * 0.54f }, nullptr);
	snprintf(text, sizeof text, "%.0f km/h", std::fabs(car.speed) * 3.6);
	spot_for("speed", { cx - r * 0.4f, cy + r * 0.55f }, { cx + r * 0.4f, cy + r * 0.8f }, text);
	snprintf(text, sizeof text, "%.0f rpm", now.rpm);
	spot_for("rpm", { cx - r * 0.75f, cy - r * 0.75f }, { cx + r * 0.75f, cy + r * 0.75f }, text);

	ImGui::SetCursorScreenPos(at);
	pedal("Brake", { foot, size.y }, mouse_brake, STOP);
	ImGui::SetCursorScreenPos({ at.x + size.x - foot, at.y });
	pedal("Gas", { foot, size.y }, mouse_gas, GO);

	// Buttons left of the gauge, numbers on its right.
	const float room = size.x / 2 - r - foot - 36, wide = (room - 10) / 2, tall = (size.y - 20) / 3;
	const float bx = at.x + foot + 18;
	int spot = 0;
	auto button = [&](const char *title, bool on, const char *tip) {
		ImGui::SetCursorScreenPos({ bx + (spot % 2) * (wide + 10), at.y + (spot / 2) * (tall + 10) });
		spot++;
		ImGui::PushStyleColor(ImGuiCol_Button, on ? theme->lit : theme->deep);
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, on ? theme->lit : theme->hover);
		ImGui::PushStyleColor(ImGuiCol_ButtonActive, theme->steel);
		ImGui::PushStyleColor(ImGuiCol_Text, on ? theme->lit_ink : theme->bright);
		const bool pressed = ImGui::Button(title, { wide, tall });
		ImGui::PopStyleColor(4);
		explain_text(tip);
		return pressed;
	};
	auto turned = [&](SDL_Scancode key) {
		SDL_Event e{};
		e.type = SDL_KEYDOWN;
		e.key.keysym.scancode = key;
		event(e);
	};
	if (automatic) {
		if (button("Drive", !backwards, "Forwards. It stops first if it rolls backwards"))
			backwards = false;
		if (button("Reverse", backwards, "Backwards. It stops first if it rolls forwards"))
			backwards = true;
	} else {
		if (button("Gear down", false, "Q, or the left shoulder of a gamepad"))
			turned(SDL_SCANCODE_Q);
		if (button("Gear up", false, "E, or the right shoulder of a gamepad"))
			turned(SDL_SCANCODE_E);
	}
	if (button("Automatic", automatic, "F switches between automatic and manual"))
		turned(SDL_SCANCODE_F), save();
	if (button("Antilag", antilag, "Keeps the turbo spinning off the gas, on engines that have it"))
		antilag = !antilag;
	const bool on = ignition && (!now.stalled || starting);
	if (button(on ? "Stop engine" : "Start engine", !on, "I does the same. The gas starts it too"))
		turn_key();
	button("Handbrake", mouse_hand, "Hold it, or the space bar");
	mouse_hand = ImGui::IsItemActive();

	const float nx = at.x + size.x / 2 + r + 18;
	int row = 0;
	auto number = [&](const char *what, const char *key, const char *format, double value, double shown) {
		snprintf(text, sizeof text, format, shown);
		const ImVec2 p{ nx + (row % 2) * (wide + 10), at.y + (row / 2) * (tall + 10) };
		row++;
		ImGui::SetCursorScreenPos(p);
		ImGui::InvisibleButton(what, { wide, tall });
		draw->AddRectFilled(p, { p.x + wide, p.y + tall }, ImGui::IsItemHovered() ? theme->hover : theme->deep, 10);
		middle_text(draw, big, std::min(tall * 0.46f, 30.0f), { p.x + wide / 2, p.y + tall * 0.36f }, theme->bright, text);
		middle_text(draw, normal, 16, { p.x + wide / 2, p.y + tall * 0.76f }, theme->pale, what);
		snprintf(text, sizeof text, format, value);
		explain(key, text);
	};
	// Off the gas the car turns the engine, and then these two are below zero. Dials show that as 0, so this
	// does too, and what it really is stands in the explanation. Around idle it only wobbles.
	const bool diesel = built.block.diesel, braked = now.shaft_torque_nm < 0 && now.rpm > info.idle_rpm * 1.25f && !now.stalled;
	auto twist = [&](const char *what, const char *format, double value) {
		number(what, now.on_limiter ? "limiter" : braked ? diesel ? "braking_diesel" : "braking" : what, format, braked || now.on_limiter ? std::round(value) + 0.0 : std::max(value, 0.0), std::max(value, 0.0)); // + 0 because of -0.
	};
	twist("torque", "%.0f Nm", now.shaft_torque_nm);
	twist("power", "%.0f hp", now.shaft_torque_nm * now.rpm * PI / 30 / 745.7);
	const bool belt = built.turbo.kind != Charger::Turbo;
	if (built.turbo.boost_bar > 0)
		number("boost", belt ? "boost_belt" : "boost_turbo", "%.2f bar", now.boost_bar, now.boost_bar);
	else
		number("manifold", "manifold", "%.0f kPa", now.manifold_kpa, now.manifold_kpa);
	number("air to fuel", diesel ? "afr_diesel" : "afr", "%.1f", now.afr, now.afr);
	number("coolant", "coolant", "%.0f °C", now.coolant_c, now.coolant_c);
	number("exhaust", "exhaust", "%.0f °C", now.exhaust_c, now.exhaust_c);
	ImGui::End();
	ImGui::PopStyleVar();
}

} // namespace ngen
