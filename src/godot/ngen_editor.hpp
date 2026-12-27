// What Ngen adds to Godot's editor: a panel over the settings to listen to the engine and see its dyno, a button
// that builds an engine of one's own, the presets by their real names, and an explanation for every setting.
#pragma once

namespace godot {

// Godot's editor calls these, and a finished game never does.
void start_ngen_editor();
void stop_ngen_editor();

} // namespace godot
