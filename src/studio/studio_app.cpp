#include "studio_app.hpp"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <memory>

#include <imgui.h>
#include <implot.h>
#include <nlohmann/json.hpp>

#include "core/cfd_dyno.hpp"
#include "parts.hpp"

namespace ngen {

namespace {

constexpr ImU32 GROUND = IM_COL32(163, 35, 27, 255), DEEP = IM_COL32(125, 23, 17, 255), FACE = IM_COL32(247, 245, 239, 255), INK = IM_COL32(27, 23, 22, 255),
	SOFT = IM_COL32(93, 85, 81, 255), STEEL = IM_COL32(201, 204, 206, 255), GO = IM_COL32(244, 194, 27, 255), STOP = IM_COL32(224, 83, 63, 255);
constexpr float PI = 3.14159265f;

ImVec4 mix(ImU32 colour, float light = 1) {
	ImVec4 c = ImGui::ColorConvertU32ToFloat4(colour);
	return { std::min(c.x * light, 1.0f), std::min(c.y * light, 1.0f), std::min(c.z * light, 1.0f), c.w };
}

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
bool slim_slider(const char *title, const char *tip, float &value, float low, float high, const char *format) {
	char text[64];
	snprintf(text, sizeof text, format, value);
	ImGui::TextUnformatted(title);
	ImGui::SetItemTooltip("%s", tip);
	ImGui::SameLine(ImGui::GetContentRegionMax().x - ImGui::CalcTextSize(text).x);
	ImGui::TextUnformatted(text);
	ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, { 0, 0 });
	const bool moved = ImGui::SliderFloat((std::string("##") + title).c_str(), &value, low, high, "", ImGuiSliderFlags_AlwaysClamp | ImGuiSliderFlags_NoInput);
	ImGui::PopStyleVar();
	ImGui::SetItemTooltip("%s", tip);
	return moved;
}

constexpr ImGuiWindowFlags PANEL = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus;

} // namespace

StudioApp::StudioApp() = default;

StudioApp::~StudioApp() {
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
	esim_set_turbo_sound(sim, turbo);
	set_sound(sound);
	const std::vector<double> kept = values;
	choose(name);
	if (kept.size() == values.size() && kept != values) {
		values = kept;
		tune();
	}
	if (!audio.start(sim, silent))
		trouble = "No sound: " + audio.problem;
	return true;
}

// --- The engine and its driver

void StudioApp::choose(const std::string &wanted) {
	EngineSpec spec;
	if (!find_preset(wanted, spec) || !esim_load_preset(sim, spec.name.c_str()))
		return;
	name = spec.name;
	built = spec;
	values.clear();
	for (const Slider &s : sliders())
		values.push_back(s.of(built));
	esim_get_engine_info(sim, &info);
	car.speed = 0;
	car.weigh(info.car_mass_kg);
	hand_gear = 1;
	backwards = false;
	dirty = false;
	trouble.clear();
	view.build(built);
	read_dyno();
	original = measured;
}

void StudioApp::set_part(size_t which, double value) {
	values.at(which) = value;
	tune();
}

void StudioApp::set_sound(int which) {
	sound = std::clamp(which, 0, 2);
	if (!esim_set_sound(sim, esim_sound_t(sound))) {
		sound = ESIM_SOUND_GAME;
		esim_set_sound(sim, ESIM_SOUND_GAME);
		trouble = "This engine can't play the realistic sound.";
	}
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
	since_dyno = 0;
}

void StudioApp::read_dyno() {
	float rpm[128], nm[128];
	const uint32_t count = esim_get_dyno(sim, rpm, nm, 128);
	measured.rpm.assign(rpm, rpm + count);
	measured.nm.assign(nm, nm + count);
	measured.hp.clear();
	for (uint32_t i = 0; i < count; i++)
		measured.hp.push_back(nm[i] * rpm[i] * PI / 30 / 745.7f);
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
	if (event.type == SDL_CONTROLLERBUTTONDOWN)
		switch (event.cbutton.button) {
			case SDL_CONTROLLER_BUTTON_RIGHTSHOULDER: shift(1); break;
			case SDL_CONTROLLER_BUTTON_LEFTSHOULDER: shift(-1); break;
			case SDL_CONTROLLER_BUTTON_Y: automatic = !automatic; break;
			case SDL_CONTROLLER_BUTTON_B: inside = !inside; break;
		}
	if (event.type == SDL_KEYDOWN && !event.key.repeat && !typing)
		switch (event.key.keysym.scancode) {
			case SDL_SCANCODE_E: shift(1); break;
			case SDL_SCANCODE_Q: shift(-1); break;
			case SDL_SCANCODE_F: automatic = !automatic; break;
			case SDL_SCANCODE_I: ignition = !ignition; break;
			case SDL_SCANCODE_C: inside = !inside; break;
			case SDL_SCANCODE_R: set_sound((sound + 1) % 3); break;
			default: break;
		}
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
	// A key is all or nothing, but a foot takes a moment.
	const double quick = std::min(1.0, seconds * 14);
	gas += (up - gas) * quick, brake += (down - brake) * quick;

	esim_controls_t c{};
	c.throttle = float(gas);
	c.brake = float(brake);
	c.seat_blend = inside;
	c.gear = automatic ? (backwards ? -1 : 1) : hand_gear;
	c.automatic = automatic;
	c.ignition_on = ignition;
	c.antilag = antilag;
	c.starter = starter || (ignition && now.stalled && gas > 0.3); // The pedal starts it, too.
	c.handbrake = hand;
	c.condition = 1;
	for (double left = std::min(seconds, 0.1); left > 1e-6;) {
		const double step = std::min(left, 1 / 120.0);
		left -= step;
		c.car_speed_mps = float(car.speed);
		esim_set_controls(sim, &c);
		esim_step_physics(sim, float(step));
		esim_get_telemetry(sim, &now);
		car.roll(now.wheel_torque_nm, info.wheel_radius_m, brake, hand, step);
	}
	cylinder_count = esim_get_cylinders(sim, cylinders.data(), unsigned(cylinders.size()));
	view.learn(cylinders.data(), cylinder_count);
}

// --- Saved between runs

void StudioApp::save() const {
	const std::string path = settings_file();
	if (path.empty())
		return;
	std::ofstream file(path);
	file << nlohmann::json{ { "engine", name }, { "parts", values }, { "sound", sound }, { "recordings", recordings }, { "turbo", turbo }, { "inside", inside }, { "automatic", automatic }, { "volume", volume }, { "pace", pace }, { "view", view.shown } }.dump(1);
}

void StudioApp::load_saved() {
	std::ifstream file(settings_file());
	const nlohmann::json saved = nlohmann::json::parse(file, nullptr, false);
	if (!saved.is_object())
		return;
	try {
		EngineSpec known;
		const std::string wanted = saved.value("engine", name);
		if (!find_preset(wanted, known))
			return;
		name = wanted;
		values = saved.value("parts", values);
		const std::vector<Slider> &all = sliders();
		if (values.size() != all.size())
			values.clear();
		for (size_t i = 0; i < values.size(); i++)
			if (all[i].fits(known))
				values[i] = std::clamp(values[i], all[i].low, all[i].high);
		// It used to be a switch with two sides.
		sound = std::clamp(saved.value("sound", int(saved.value("realistic", true))), 0, 2);
		recordings = std::clamp(saved.value("recordings", recordings), 0.0f, 1.0f);
		turbo = std::clamp(saved.value("turbo", turbo), 0.0f, 1.0f);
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
	s.WindowBorderSize = s.FrameBorderSize = s.PopupBorderSize = s.TabBorderSize = 0;
	auto set = [&](ImGuiCol which, ImU32 colour, float light = 1) { s.Colors[which] = mix(colour, light); };
	set(ImGuiCol_Text, INK), set(ImGuiCol_TextDisabled, SOFT);
	set(ImGuiCol_WindowBg, FACE), set(ImGuiCol_PopupBg, FACE);
	const ImU32 field = IM_COL32(226, 221, 211, 255), over = IM_COL32(214, 208, 196, 255);
	set(ImGuiCol_FrameBg, field), set(ImGuiCol_FrameBgHovered, over), set(ImGuiCol_FrameBgActive, over);
	set(ImGuiCol_SliderGrab, GROUND), set(ImGuiCol_SliderGrabActive, DEEP), set(ImGuiCol_CheckMark, GROUND);
	set(ImGuiCol_Button, field), set(ImGuiCol_ButtonHovered, over), set(ImGuiCol_ButtonActive, STEEL);
	set(ImGuiCol_Header, field), set(ImGuiCol_HeaderHovered, over), set(ImGuiCol_HeaderActive, over);
	set(ImGuiCol_Tab, field), set(ImGuiCol_TabHovered, over), set(ImGuiCol_TabSelected, STEEL);
	set(ImGuiCol_Separator, over), set(ImGuiCol_ScrollbarBg, FACE), set(ImGuiCol_ScrollbarGrab, over);
	ImPlotStyle &p = ImPlot::GetStyle();
	p.LineWeight = 2.6f;
	p.PlotBorderSize = 0;
	p.Colors[ImPlotCol_FrameBg] = p.Colors[ImPlotCol_PlotBg] = ImVec4(0, 0, 0, 0);
	p.Colors[ImPlotCol_AxisText] = p.Colors[ImPlotCol_LegendText] = p.Colors[ImPlotCol_TitleText] = mix(INK);
	p.Colors[ImPlotCol_AxisGrid] = mix(IM_COL32(27, 23, 22, 60));
	p.Colors[ImPlotCol_LegendBg] = mix(IM_COL32(247, 245, 239, 210));
}

void StudioApp::frame(double seconds) {
	drive(seconds);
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
	hole[0] = x / all.x, hole[1] = (low + gap * 2 + 44) / all.y, hole[2] = w / all.x, hole[3] = (high - 44) / all.y;

	// The slow motion of the engine, and the mouse that turns it.
	ImGui::SetNextWindowPos({ x, high + gap - 44 });
	ImGui::SetNextWindowSize({ w, 44 });
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, { 0, 6 });
	ImGui::Begin("slow", nullptr, PANEL | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar);
	view.slower = pace > 0.98f ? 1 : std::max(1.0, std::round(pow(300, 1 - pace) / 1.6));
	char text[64];
	snprintf(text, sizeof text, view.slower <= 1 ? "As fast as it really is" : "%.0f times slower", view.slower);
	ImGui::AlignTextToFramePadding();
	ImGui::PushStyleColor(ImGuiCol_Text, FACE);
	ImGui::TextUnformatted(text);
	ImGui::PopStyleColor();
	// All of the engine, without its near half, or only what moves.
	const char *shown[] = { "Whole", "Cut open", "Moving parts" };
	const float buttons = 236;
	ImGui::SameLine(170);
	ImGui::SetNextItemWidth(std::max(40.0f, w - 170 - buttons - 12));
	ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, { 0, 2 });
	ImGui::SliderFloat("##pace", &pace, 0, 1, "", ImGuiSliderFlags_NoInput | ImGuiSliderFlags_AlwaysClamp);
	ImGui::PopStyleVar();
	if (ImGui::IsItemDeactivatedAfterEdit())
		save();
	for (int i = 0; i < 3; i++) {
		ImGui::SameLine(i ? 0 : std::max(222.0f, w - buttons), i ? 4 : 0);
		const bool on = view.shown == i;
		if (on) {
			ImGui::PushStyleColor(ImGuiCol_Button, FACE);
			ImGui::PushStyleColor(ImGuiCol_Text, INK);
		}
		if (ImGui::Button(shown[i])) {
			view.shown = i;
			save();
		}
		if (on)
			ImGui::PopStyleColor(2);
	}
	ImGui::End();
	ImGui::PopStyleVar();
	const ImGuiIO &io = ImGui::GetIO();
	const bool over = io.MousePos.x > x && io.MousePos.x < x + w && io.MousePos.y < high - 32;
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
	if (ImGui::BeginCombo("##engine", preset_title(name), ImGuiComboFlags_HeightLargest)) {
		for (const std::string &each : preset_names())
			if (ImGui::Selectable(preset_title(each), each == name)) {
				choose(each);
				save();
			}
		ImGui::EndCombo();
	}
	ImGui::PushTextWrapPos();
	ImGui::TextDisabled("%s", built.about.c_str());
	ImGui::PopTextWrapPos();
	static const char *const SOUNDS[] = { "Gunkride's sound", "Realistic sound", "With real recordings" };
	if (ImGui::BeginCombo("##which sound", SOUNDS[sound])) {
		for (int i = 0; i < 3; i++)
			if (ImGui::Selectable(SOUNDS[i], i == sound)) {
				set_sound(i);
				save();
			}
		ImGui::EndCombo();
	}
	ImGui::SetItemTooltip("The R key switches too. The third one plays the engine through a real pipe and street.");
	if (sound == ESIM_SOUND_RECORDED) {
		float share = recordings * 100;
		if (slim_slider("Real recordings", "None sounds like the realistic sound.", share, 0, 100, "%.0f%%"))
			esim_set_recordings(sim, recordings = share / 100);
		if (ImGui::IsItemDeactivatedAfterEdit())
			save();
	}
	if (ImGui::Checkbox("In the car", &inside))
		save();
	float loud = volume * 100;
	if (slim_slider("Volume", "Of this app only.", loud, 0, 100, "%.0f%%"))
		audio.volume = volume = loud / 100;
	if (ImGui::IsItemDeactivatedAfterEdit())
		save();
	if (built.turbo.boost_bar > 0) {
		float share = turbo * 100;
		if (slim_slider("Turbo sound", "Its whistle, and the air it lets out when you lift.", share, 0, 100, "%.0f%%"))
			esim_set_turbo_sound(sim, turbo = share / 100);
		if (ImGui::IsItemDeactivatedAfterEdit())
			save();
	}
	ImGui::Separator();
	bool changed = false;
	for (size_t i = 0; i < sliders().size(); i++) {
		const Slider &s = sliders()[i];
		if (!s.fits(built))
			continue;
		float v = float(values[i] * s.scale);
		ImGui::PushID(int(i));
		if (slim_slider(s.name, s.about, v, float(s.low * s.scale), float(s.high * s.scale), s.format)) {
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
	if (!trouble.empty()) {
		ImGui::PushStyleColor(ImGuiCol_Text, GROUND);
		ImGui::TextWrapped("%s", trouble.c_str());
		ImGui::PopStyleColor();
	}
	ImGui::PopItemWidth();
	ImGui::End();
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
			if (!measured.rpm.empty()) {
				const size_t nm = best(measured.nm), hp = best(measured.hp);
				ImGui::PushFont(big);
				ImGui::Text("%.0f hp", measured.hp[hp]);
				ImGui::PopFont();
				ImGui::SameLine();
				ImGui::TextDisabled("at %.0f rpm", measured.rpm[hp]);
				ImGui::PushFont(big);
				ImGui::Text("%.0f Nm", measured.nm[nm]);
				ImGui::PopFont();
				ImGui::SameLine();
				ImGui::TextDisabled("at %.0f rpm", measured.rpm[nm]);
			}
			if (!measured.rpm.empty() && ImPlot::BeginPlot("##dyno", { -1, -1 }, still)) {
				double top = 0;
				for (const Curve *c : { &measured, &original })
					for (size_t i = 0; i < c->nm.size(); i++)
						top = std::max({ top, double(c->nm[i]), double(c->hp[i]) });
				ImPlot::SetupAxes("rpm", nullptr);
				ImPlot::SetupAxesLimits(0, measured.rpm.back() * 1.03, 0, top * 1.12, ImPlotCond_Always);
				ImPlot::SetupLegend(ImPlotLocation_NorthWest);
				auto line = [&](const char *title, const Curve &c, const std::vector<float> &what, ImU32 colour, float weight) {
					ImPlot::SetNextLineStyle(mix(colour), weight);
					ImPlot::PlotLine(title, c.rpm.data(), what.data(), int(c.rpm.size()));
				};
				if (measured.nm != original.nm) {
					line("##was nm", original, original.nm, IM_COL32(163, 35, 27, 80), 1.8f);
					line("##was hp", original, original.hp, IM_COL32(27, 23, 22, 70), 1.8f);
				}
				line("Torque, Nm", measured, measured.nm, GROUND, 3);
				line("Power, hp", measured, measured.hp, INK, 3);
				if (now.rpm > 100) {
					const double here = now.rpm;
					ImPlot::SetNextLineStyle(mix(GO), 2);
					ImPlot::PlotInfLines("##now", &here, 1);
				}
				ImPlot::EndPlot();
			}
			ImGui::EndTabItem();
		}
		if (tab("Pressure", 1)) {
			ImGui::TextDisabled("In one cylinder, over two turns of the crank");
			if (ImPlot::BeginPlot("##pressure", { -1, -1 }, still)) {
				std::array<float, 180> degrees, bars;
				for (int i = 0; i < 180; i++) {
					// Starts half a turn before the bang, so that it stands in the picture.
					degrees[size_t(i)] = float(i * 4 - 180);
					bars[size_t(i)] = view.trace[size_t((i + 135) % 180)] / 1e5f;
				}
				ImPlot::SetupAxes("degrees after the spark plug's top", "bar");
				ImPlot::SetupAxesLimits(-180, 540, 0, std::max(20.0f, *std::max_element(bars.begin(), bars.end()) * 1.12f), ImPlotCond_Always);
				ImPlot::SetNextFillStyle(mix(GROUND), 0.25f);
				ImPlot::PlotShaded("##fill", degrees.data(), bars.data(), 180);
				ImPlot::SetNextLineStyle(mix(GROUND), 3);
				ImPlot::PlotLine("##line", degrees.data(), bars.data(), 180);
				ImPlot::EndPlot();
			}
			ImGui::EndTabItem();
		}
		if (tab("Sound", 2)) {
			ImGui::TextDisabled("What the speakers get, 21 milliseconds of it");
			audio.look(wave);
			if (ImPlot::BeginPlot("##sound", { -1, -1 }, still)) {
				ImPlot::SetupAxes(nullptr, nullptr, ImPlotAxisFlags_NoDecorations, ImPlotAxisFlags_NoTickLabels);
				ImPlot::SetupAxesLimits(0, 1024, -1, 1, ImPlotCond_Always);
				ImPlot::SetNextLineStyle(mix(GROUND), 2);
				ImPlot::PlotLine("##wave", wave.data() + AudioWorker::SEEN - 1024, 1024);
				ImPlot::EndPlot();
			}
			ImGui::EndTabItem();
		}
		ImGui::EndTabBar();
	}
	ImGui::End();
}

void StudioApp::gauge(ImVec2 m, float r) {
	ImDrawList *draw = ImGui::GetWindowDrawList();
	const float step = info.redline_rpm > 11000 ? 2000.0f : info.redline_rpm < 3500 ? 500.0f : 1000.0f, most = ceilf(info.redline_rpm * 1.12f / step) * step;
	auto angle = [&](double rpm) { return float(0.75 * PI + 1.5 * PI * std::clamp(rpm / most, 0.0, 1.0)); };
	auto at = [&](float a, float distance) { return ImVec2(m.x + cosf(a) * distance, m.y + sinf(a) * distance); };
	draw->AddCircleFilled(m, r, INK, 64);
	draw->AddCircleFilled(m, r - 3, FACE, 64);
	draw->PathArcTo(m, r - 10, angle(info.redline_rpm), angle(most), 32);
	draw->PathStroke(IM_COL32(204, 38, 28, 255), 0, 9);
	const int marks = int(most / step + 0.5f), every = marks > 12 ? 2 : 1;
	for (int i = 0; i <= marks; i++) {
		const float a = angle(i * step);
		draw->AddLine(at(a, r - 5), at(a, r - (i % every ? 13 : 19)), INK, 3);
		char text[16];
		snprintf(text, sizeof text, "%g", i * step / 1000);
		if (i % every == 0)
			middle_text(draw, big, r * 0.17f, at(a, r - 34), INK, text);
	}
	const int gear = esim_get_gear(sim);
	char text[32];
	snprintf(text, sizeof text, gear < 0 ? "R" : gear == 0 ? "N" : automatic ? "D%d" : "%d", gear);
	middle_text(draw, big, r * 0.36f, { m.x, m.y + r * 0.36f }, INK, text);
	snprintf(text, sizeof text, "%.0f km/h", std::fabs(car.speed) * 3.6);
	middle_text(draw, big, r * 0.17f, { m.x, m.y + r * 0.65f }, INK, text);
	const float a = angle(needle);
	draw->AddLine(at(a + PI, r * 0.16f), at(a, r - 16), IM_COL32(204, 38, 28, 255), 5);
	draw->AddCircleFilled(m, r * 0.1f, INK, 32);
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
	draw->AddRectFilled(at, end, STEEL, 12);
	if (share > 0.02f) {
		draw->PushClipRect({ at.x, end.y - size.y * share }, end, true);
		draw->AddRectFilled(at, end, colour, 12);
		draw->PopClipRect();
	}
	for (float y = at.y + 14; y < end.y - 8; y += 18)
		draw->AddRectFilled({ at.x, y }, { end.x, y + 4 }, IM_COL32(0, 0, 0, 26));
	middle_text(draw, big, 22, { at.x + size.x / 2, end.y - 24 }, INK, title);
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
		ImGui::PushStyleColor(ImGuiCol_Button, on ? FACE : DEEP);
		ImGui::PushStyleColor(ImGuiCol_ButtonHovered, on ? FACE : IM_COL32(145, 34, 26, 255));
		ImGui::PushStyleColor(ImGuiCol_ButtonActive, STEEL);
		ImGui::PushStyleColor(ImGuiCol_Text, on ? INK : FACE);
		const bool pressed = ImGui::Button(title, { wide, tall });
		ImGui::PopStyleColor(4);
		ImGui::SetItemTooltip("%s", tip);
		return pressed;
	};
	auto turned = [&](SDL_Scancode key) {
		SDL_Event e{};
		e.type = SDL_KEYDOWN;
		e.key.keysym.scancode = key;
		event(e);
	};
	if (automatic) {
		if (button("Drive", !backwards, "Forwards") && std::fabs(car.speed) < 3)
			backwards = false;
		if (button("Reverse", backwards, "Only when it stands still") && std::fabs(car.speed) < 3)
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
	if (button(ignition ? "Stop engine" : "Start engine", !ignition, "I turns the key. T is the starter, and the gas starts it too"))
		ignition = !ignition;
	button("Handbrake", mouse_hand, "Hold it, or the space bar");
	mouse_hand = ImGui::IsItemActive();

	const float nx = at.x + size.x / 2 + r + 18;
	int row = 0;
	auto number = [&](const char *what, const char *format, double value) {
		char text[32];
		snprintf(text, sizeof text, format, std::fabs(value) < 0.5 && strstr(format, ".0f") ? 0.0 : value); // No -0.
		const ImVec2 p{ nx + (row % 2) * (wide + 10), at.y + (row / 2) * (tall + 10) };
		row++;
		draw->AddRectFilled(p, { p.x + wide, p.y + tall }, DEEP, 10);
		middle_text(draw, big, std::min(tall * 0.46f, 30.0f), { p.x + wide / 2, p.y + tall * 0.36f }, FACE, text);
		middle_text(draw, normal, 16, { p.x + wide / 2, p.y + tall * 0.76f }, IM_COL32(235, 205, 198, 255), what);
	};
	number("torque", "%.0f Nm", now.shaft_torque_nm);
	number("power", "%.0f hp", now.shaft_torque_nm * now.rpm * PI / 30 / 745.7);
	number("boost", "%.2f bar", now.boost_bar);
	number("air to fuel", "%.1f", now.afr);
	number("coolant", "%.0f °C", now.coolant_c);
	number("exhaust", "%.0f °C", now.exhaust_c);
	ImGui::End();
	ImGui::PopStyleVar();
}

} // namespace ngen
