// Ngen Studio, the desktop app.
//
//     ngen_studio                  play
//     ngen_studio --tour <folder>  play by itself without sound, save pictures and stop. For testing.
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include <SDL.h>
#include <SDL_opengl.h>
#include <imgui.h>
#include <imgui_impl_opengl3.h>
#include <imgui_impl_sdl2.h>
#include <implot.h>

#include "studio_app.hpp"

extern const unsigned char ngen_font_medium[], ngen_font_bold[];
extern const unsigned ngen_font_medium_size, ngen_font_bold_size;

static int fail(const std::string &why) {
	fprintf(stderr, "ngen_studio: %s\n", why.c_str());
	SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Ngen Studio", why.c_str(), nullptr);
	return 1;
}

static bool picture(const std::string &path, int width, int height) {
	std::vector<unsigned char> row(size_t(width) * 4 * size_t(height)), turned(row.size());
	glPixelStorei(GL_PACK_ALIGNMENT, 1);
	glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, row.data());
	for (int y = 0; y < height; y++)
		memcpy(&turned[size_t(y) * size_t(width) * 4], &row[size_t(height - 1 - y) * size_t(width) * 4], size_t(width) * 4);
	SDL_Surface *all = SDL_CreateRGBSurfaceWithFormatFrom(turned.data(), width, height, 32, width * 4, SDL_PIXELFORMAT_RGBA32);
	const bool fine = all && SDL_SaveBMP(all, path.c_str()) == 0;
	SDL_FreeSurface(all);
	return fine;
}

int main(int count, char **words) {
	const std::string tour = count == 3 && !strcmp(words[1], "--tour") ? words[2] : "";
	if (count > 1 && tour.empty()) {
		puts("ngen_studio [--tour <folder>]");
		return 2;
	}
#ifdef SDL_HINT_WINDOWS_DPI_SCALING
	SDL_SetHint(SDL_HINT_WINDOWS_DPI_SCALING, "1");
#endif
	if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0)
		return fail(SDL_GetError());
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 3);
	SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
	SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 1);
	SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, 4);
	const Uint32 flags = SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE | SDL_WINDOW_ALLOW_HIGHDPI;
	auto open = [&] { return SDL_CreateWindow("Ngen Studio", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 1280, 800, flags); };
	SDL_Window *window = open();
	SDL_GLContext context = window ? SDL_GL_CreateContext(window) : nullptr;
	if (!context) {
		// Some old graphics can't smooth the edges.
		if (window)
			SDL_DestroyWindow(window);
		SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 0);
		SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, 0);
		window = open();
		context = window ? SDL_GL_CreateContext(window) : nullptr;
	}
	if (!context)
		return fail(std::string("needs OpenGL 3.3. ") + SDL_GetError());
	SDL_SetWindowMinimumSize(window, 1080, 640);
	SDL_GL_MakeCurrent(window, context);
	SDL_GL_SetSwapInterval(1);

	ImGui::CreateContext();
	ImPlot::CreateContext();
	ImGuiIO &io = ImGui::GetIO();
	io.IniFilename = nullptr;
	int points = 1, pixels = 1, high = 1;
	SDL_GetWindowSize(window, &points, nullptr);
	SDL_GL_GetDrawableSize(window, &pixels, nullptr);
	const float sharp = float(pixels) / float(points > 0 ? points : 1);
	ImFontConfig plain;
	plain.FontDataOwnedByAtlas = false;
	auto font = [&](const unsigned char *data, unsigned size, float tall) {
		return io.Fonts->AddFontFromMemoryTTF(const_cast<unsigned char *>(data), int(size), tall * sharp, &plain);
	};
	ImFont *normal = font(ngen_font_medium, ngen_font_medium_size, 19);
	ImFont *big = font(ngen_font_bold, ngen_font_bold_size, 32);
	io.FontGlobalScale = 1 / sharp;
	ImGui_ImplSDL2_InitForOpenGL(window, context);
	ImGui_ImplOpenGL3_Init("#version 330 core");

	int result = 0;
	{
		auto app = std::make_unique<ngen::StudioApp>();
		std::string why;
		app->set_fonts(normal, big);
		if (!app->start(!tour.empty(), why)) {
			result = fail(why);
		} else {
			Uint64 before = SDL_GetPerformanceCounter();
			double slowest = 0, total = 0;
			int built_at = -1000;
			for (int frame = 0, running = 1; running; frame++) {
				for (SDL_Event event; SDL_PollEvent(&event);) {
					ImGui_ImplSDL2_ProcessEvent(&event);
					app->event(event);
					if (event.type == SDL_QUIT || (event.type == SDL_WINDOWEVENT && event.window.event == SDL_WINDOWEVENT_CLOSE))
						running = 0;
				}
				const Uint64 tick = SDL_GetPerformanceCounter();
				double seconds = double(tick - before) / double(SDL_GetPerformanceFrequency());
				before = tick;
				if (!tour.empty())
					seconds = 1 / 60.0;
				ImGui_ImplOpenGL3_NewFrame();
				ImGui_ImplSDL2_NewFrame();
				ImGui::NewFrame();
				app->frame(seconds);
				ImGui::Render();
				SDL_GL_GetDrawableSize(window, &pixels, &high);
				glViewport(0, 0, pixels, high);
				const ImVec4 ground = app->ground();
				glClearColor(ground.x, ground.y, ground.z, 1);
				glClear(GL_COLOR_BUFFER_BIT);
				app->draw_engine(pixels, high);
				ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
				if (!tour.empty()) {
					const double worked = double(SDL_GetPerformanceCounter() - tick) / double(SDL_GetPerformanceFrequency());
					if (frame > 5)
						slowest = std::max(slowest, worked), total += worked;
					app->save_to(tour);
					auto snap = [&](const char *name) {
						const auto &t = app->telemetry();
						printf("%-8s %5.0f rpm %4.0f km/h, %u cylinders, broken %d, stalled %d\n", name, t.rpm, app->speed() * 3.6, t.cylinder_count, t.broken, t.stalled);
						if (t.broken || t.stalled || !picture(tour + "/" + name + ".bmp", pixels, high))
							result = 1;
					};
					if (frame == 0) app->pretend(0, 0);
					if (frame == 60) snap("idle"), app->pretend(1, 0);
					if (frame == 260) snap("drive"), app->set_part(0, 1.5), app->set_part(2, 24), app->show_plot(1);
					if (frame == 420) snap("tuned"), app->show_plot(0);
					if (frame == 560) snap("dyno"), app->set_sound(ESIM_SOUND_RECORDED), app->choose("red_bull_rb1"), app->show_plot(2);
					if (frame == 700) snap("v10"), app->choose("mazda_rx7_fc"), app->pretend(0.3, 0);
					if (frame == 840) {
						snap("rotary"), app->pretend(1, 0);
						ngen::EnginePlan own;
						own.shape = ngen::Rows::V90, own.cylinders = 8, own.bore_mm = 101, own.stroke_mm = 88, own.redline_rpm = 6500;
						app->set_plan(own), app->show_panel(2), app->show_plot(3);
						built_at = 1 << 30;
					}
					if (frame > 700 && built_at == 1 << 30 && !app->building())
						built_at = frame, app->show_panel(2);
					if (frame > 700 && built_at == 1 << 30)
						SDL_Delay(10);
					if (frame == built_at + 200) snap("own"), app->save_sounds(), app->show_plot(1), app->show_panel(3);
					if (frame == built_at + 260) {
						// Off, and on again in first gear, where the wheels hold the engine.
						snap("health"), app->pretend(0, 0), app->put_in(1), app->turn_key();
					}
					if (frame == built_at + 380) {
						if (!app->telemetry().stalled)
							puts("the key doesn't stop it"), result = 1;
						app->turn_key();
					}
					// The sounds are saved beside the pictures.
					if (frame == built_at + 610 && app->saving_sounds())
						built_at++, SDL_Delay(10);
					if (frame == built_at + 620) {
						if (app->sounds_file().empty())
							puts("the sounds aren't saved"), result = 1;
						printf("sounds: %s\n", app->sounds_file().c_str());
						snap("started");
						printf("frames: %.1f ms of work each, the slowest %.1f ms\n", total / (frame - 5) * 1000, slowest * 1000);
						running = 0;
					}
				}
				SDL_GL_SwapWindow(window);
			}
		}
	}
	ImGui_ImplOpenGL3_Shutdown();
	ImGui_ImplSDL2_Shutdown();
	ImPlot::DestroyContext();
	ImGui::DestroyContext();
	SDL_GL_DeleteContext(context);
	SDL_DestroyWindow(window);
	SDL_Quit();
	return result;
}
