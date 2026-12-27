// The window of Ngen Studio: the driver's seat, the engine in 3D, the parts and the dyno.
#pragma once
#include <array>
#include <future>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include <SDL.h>

#include "audio/audio_worker.hpp"
#include "core/engine_plan.hpp"
#include "core/simple_car.hpp"
#include "core/topology.hpp"
#include "engine_view.hpp"
#include "ngen/engine_sim.h"
#include "themes.hpp"

struct ImFont;
struct ImVec2;
struct ImVec4;

namespace ngen {

struct LoopWork; // Its header and that of Windows, which main.cpp needs, don't go together.

class StudioApp {
public:
	StudioApp();
	~StudioApp();
	bool start(bool silent, std::string &why);
	void set_fonts(ImFont *plain, ImFont *large) { normal = plain, big = large; }
	void event(const SDL_Event &event);
	void frame(double seconds);
	void draw_engine(int width, int height); // Before the window's own things, in pixels.

	ImVec4 ground() const; // What is behind it all.
	void wear(const std::string &key); // One of themes().

	// For --tour, which plays by itself.
	void pretend(double gas_, double brake_) { fake_gas = gas_, fake_brake = brake_; }
	void choose(const std::string &name);
	void turn_key(); // Starts the engine, or stops it.
	void put_in(int gear) { automatic = false, hand_gear = gear; }
	void set_part(size_t which, double value);
	void set_sound(int which);
	void show_plot(int which) { ask_plot = which; }
	void show_panel(int which) { ask_panel = which; }
	void set_plan(const EnginePlan &wanted); // And builds it.
	void save_sounds(); // Of the engine as it is now, as a zip file for a game.
	void save_to(const std::string &folder) { save_folder = folder; } // And not in the downloads.
	const std::string &sounds_file() const { return packed; }
	bool saving_sounds() const { return packing.valid(); }
	bool building() const { return in_work.valid() || plan_waits; }
	const std::string &problem() const { return trouble; }
	const esim_telemetry_t &telemetry() const { return now; }
	double speed() const { return car.speed; }

private:
	bool play(bool silent);
	void drive(double seconds);
	void tune();
	void read_dyno();
	void forget_dyno() { settled = before = {}; } // So that the next change has nothing to be compared with.
	void look_like_the_page();
	void set_panels(float light);
	void theme_dots(float right, float top);
	void side_panel(ImVec2 at, ImVec2 size);
	void sound_tab();
	void parts_tab();
	void build_tab();
	void health_tab();
	void sounds_button();
	void work_on_sounds();
	void pipes_plot();
	void pressure_plots(int flags);
	void sound_plots(int flags);
	void take(const EngineSpec &spec, bool keep_going);
	void build_plan(const EnginePlan &wanted);
	void work_on_plan();
	void put_back();
	void plots(ImVec2 at, ImVec2 size);
	void dashboard(ImVec2 at, ImVec2 size);
	void gauge(ImVec2 middle, float radius);
	bool pedal(const char *name, ImVec2 size, double &pressed, unsigned colour);
	void save() const;
	void load_saved();

	esim_handle_t *sim = nullptr;
	AudioWorker audio;
	EngineView view;
	SimpleCar car;
	esim_telemetry_t now{};
	esim_engine_info_t info{};
	std::array<esim_cyl_telemetry_t, 32> cylinders{};
	unsigned cylinder_count = 0;

	EngineSpec built;
	std::string name = "subaru_impreza_wrx";
	std::vector<double> values;
	bool dirty = false;
	// The parts that were saved for the engine of one's own, while it is still being worked out at the start.
	bool restoring = false;
	std::vector<double> kept;
	// The engine of one's own. Working out how loud a new one is takes a moment, so that goes on beside the window.
	// The plan is only a drawing until somebody asks for the engine.
	EnginePlan plan, built_plan;
	bool ever_built = false, plan_waits = false, unwanted = false;
	std::future<EngineSpec> in_work;
	float build_foot = 92; // How much room there is under its choices.
	// Its sounds for a game, which are also made beside the window. The work outlives the future that uses it.
	std::unique_ptr<LoopWork> pack_work;
	std::future<std::string> packing;
	std::string save_folder;
	std::string packed, pack_trouble; // Where the last ones are, or why they aren't.
	float condition = 1, misfire = 0, radiator = 0;
	double since_change = 0, since_dyno = 0;
	std::string trouble;
	struct Curve {
		std::vector<float> rpm, nm, hp;
	} measured, settled, before; // As it is now, as the dyno last finished it, and that from before the last change.
	bool measuring = false;

	int sound = ESIM_SOUND_REALISTIC;
	int place = 0;
	float recordings = 1, turbo = 0.6f, screamer = 0, tyres = 0.6f, gears = 0.6f, wind = 0;
	bool inside = false, automatic = true, ignition = true, antilag = true;
	bool starting = false, clutch_down = false;
	int hand_gear = 1;
	bool backwards = false, mouse_hand = false;
	double gas = 0, brake = 0, mouse_gas = 0, mouse_brake = 0, fake_gas = -1, fake_brake = -1;
	SDL_GameController *pad = nullptr;
	double needle = 0;
	float pace = 0.33f, volume = 0.8f;
	int ask_plot = -1, ask_panel = -1;
	float hole[4] = {}; // Where the engine shows, as shares of the window from the lower left.
	Theme worn = themes().front(); // As it is with its panels.
	const Theme *const theme = &worn;
	std::map<std::string, float> panels; // How light they are in each theme where somebody chose that.
	ImFont *normal = nullptr, *big = nullptr;
	std::array<float, AudioWorker::SEEN> wave{};
	std::array<float, 160> spectrum{};
	float pipe_swing = 0.1f;
};

} // namespace ngen
