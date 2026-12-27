# Ngen — Open-Source Standalone Engine Simulator & Studio

**License:** MIT (100% open source)
**Targets:** Linux (`x86_64`) and Windows (`x86_64` cross-compiled from Linux via `x86_64-w64-mingw32-g++-posix`)
**Origin:** Extracted and expanded from Gunkride (`native/live_engine/*`, `tools/engine_sounds/*`, `scripts/car/*`).

---

## Core Architecture Rules (Read Before Editing)

### 1. Separation of Layers
- `src/core/` (`ngen_core`) MUST remain **100% free of UI, SDL2, OpenGL, and audio-device dependencies** so it compiles cleanly into a standalone shared/static library (`libngen_core.so` / `ngen_core.dll` / `libngen_core.a`) usable by any game engine via `include/ngen/engine_sim.h`.
- `src/studio/` (`ngen_studio`) uses **SDL2 + OpenGL3 + Dear ImGui (built-in GL3 loader) + ImPlot + ImGui ImDrawList** for 2D cutaway/pipe rendering + **miniaudio** for audio output.
- Keep `-ffast-math -fno-finite-math-only` scoped **only** to `live_core.cpp` (never to `engine_step.cpp` or `pipe_gas*.cpp`, and never globally on ImGui/ImPlot/JSON, which may rely on IEEE NaN/Inf checks). Always keep `-fno-finite-math-only` with `-ffast-math` so `std::isfinite()` in `Engine::play()` works.

### 2. Sacred Audio Invariants (`live_core.cpp`)
- The gas is in `engine_step.cpp` and `pipe_gas.*`, built without `-ffast-math` so that the order of the sums is what the source says. That order is the one the compiler once chose for the original, so every sample is the same as before they were made faster. Before changing anything there, dump the samples of all presets in all three sounds, and compare them bit by bit afterwards. `pipe_gas.inl` is built for 4 cells at once and, with AVX2, for 8; both have to give the same numbers, and nothing from the standard library may be used in it.
- **NEVER alter the acoustic DSP chain in `live::Engine::sample()`:**
  - Nonlinear wave-steepening delay (`steep_at`, `rasp`)
  - Modal ringing `Bells` (`block`, per-cylinder `own`, `pipe_steel`, `valves`)
  - `Ear` perceptual loudness balancing (`ear_air`, `ear_block`, `ear_steel`, `ear_valves`, `ear_all`)
  - Ground/body reflections (`dull[3]`)
  - Presence shelf (`band_low` 900 Hz / `band_high` 6500 Hz)
  - **Sub-180 Hz `rumble` (`sound += 0.7f * rumble`)** — harsh highs are strictly bad; keep the low end intact.
  - Dual-stage 38 Hz DC high-pass (`low_out`, `low_out2`), auto-leveler (`powf(..., 0.42f)`), `tanhf` soft clipper, and 0.15 s `fade_in`.
- Audio worker thread MUST enable FTZ/DAZ (`_mm_setcsr(_mm_getcsr() | 0x8040)`) to avoid denormal CPU spikes in IIR `Bells`.
- Any optional extra cues (turbo spool whine, BOV/flutter sound) must be synthesized **outside** `live::Engine::sample()` and toggleable.

- `RealVoice` (`real_voice.*`) is a second, more realistic sound beside `sample()`. It takes the raw sources from `Engine::listen()` and a recipe of its own (`make_real_recipe`). Tune realism there, from the engine's own parts and never for one engine alone. With `recorded` it plays the simulated exhaust through short recordings of a real pipe, street and car cabin (`recordings.*`, sources in `CREDITS.md`). Only add recordings whose license allows sharing them.
- `bite` and `rush` of `VoiceSpec` belong to `RealVoice` only, and at their usual 0 and 1 change nothing. With `bite` the many ways of the silencer fade out above idle: they weaken some notes, and falling revs sweep through those with a woosh.
- Noise in `RealVoice` (the rush, the belts) is held below the engine's own high notes (`held` in `sample()`), and swells with each bang. Its loudness once came from recordings of real cars, which have wind and microphone hiss in them, and Jax heard that as a constant hiss behind the quieter engines (2026-12-27). Never match noise to a recording again: compare it with the engine without it (`torn` and `whirr` of `RealMix` at 0).
- The gas is worked out with 32 bit numbers, and the rounding leaves a hiss that never stops, also with the engine standing still. `Quiet` (`quiet.hpp`) takes it out of what `RealVoice` gets from the pipes, and `Engine::rounding()` tells how loud it is. In a quiet car it was all there was above 1000 Hz. Quick changes in loudness (`stronger` in `sample()`) turn strong low notes into hiss too, so keep them slow.
- Any noise that goes uncovers clicks: the valves and the sharp edges of the bangs at idle. So check both after changing either.
- `RealVoice` also plays in stereo. The side signal is worked out beside the mono sound and never changes it: both ears together must stay the mono sound, and low notes stay in the middle.
- `CarSound` (`car_sound.*`) is the rest of the car: the tyres, the gears and the wind, each with a loudness of its own. The wind is 0 everywhere until somebody turns it up (Jax wants that). Like `TurboSound` it is added after the engine and never changes it. It is off in the C API until a game asks for it.
- The flutter in `TurboSound` is a whistle that falls in pitch and swells about ten times a second, measured from a real turbo straight six. Never build it from short puffs of low noise with a hard start: a mechanic took that for rod knock.
- The screamer pipe is in `TurboSound` too, for turbos only and off (0) until somebody turns it up. `Turbocharger::wasted` tells how much goes through the wastegate, and nothing but the sound may use it.
- In the realistic sounds a turbo is part of the pipes: `make_real_recipe` turns its gap into a `wheel` (throat, wastegate, and gas that comes out colder by the work it did) and its endless pressure into a `blower` that breathes through a snorkel. The dyno and Gunkride's sound do without, because their numbers are fitted that way. `RealVoice::beat` and `breath` tell `TurboSound` what the bangs do to the wheels, so the whistle wavers with the engine. After changing any of it, work out `real_top` of the turbo cars again. Above 2 bar of boost the air in front of the wheel is made slower to start and stop (`light` in `move_turbo()`), or it booms at the limiter. With that much boost `shaft_inertia` has to grow too, or the pressure jumps up and down.
- The turbo of an engine of one's own (`Turbos` in `engine_plan.hpp`) follows from one number, how much gas its wheels let through (`turbo_flow`), and how early it comes (`lag` in `build()`). `TurboSpec::vent` says what happens to the air at a closed throttle, and `Usual` leaves that to Gunkride's `turbo_chatters`, as the presets do.
- `Place` picks the recorded echoes: street, garage or tunnel. Big rooms play a quarter of a second from the recording, and `ring_on()` carries on from there. Louder walls make falling revs choppy, so measure that when changing them.

- Gunkride's sound (0) and its torque curve (`TorqueMode::Preset`) stay in the core, the C API, `ngen_cli`, the Godot node, the Unreal component and the tests, because Jax uses them for the game. Studio, the web page and the Godot demo don't offer or name them (Jax, 2026-12-25).

- `engine_plan.*` is the engine of one's own: a few choices, from which `build()` makes a whole `EngineSpec`. Studio's *Build* tab and `src/web/plan.js` show the same choices and limits, so change them together. Nothing is built until somebody presses BUILD.

- `src/web/engine3d.js` and `src/studio/engine_view.cpp` show the same engine, so change them together. Their crank is slower than the real one, so each bang on the screen takes over how the last real one of that cylinder went (`bang` in `live::Cylinder`, only for looking at). Misfires, the limiter and fuel cuts then show by themselves.

- The Godot node and the Unreal component have to be usable without any code (Jax, 2026-12-27), so a new choice goes into the inspector and the Details too. In Godot, `src/godot/words.inc` explains each setting, and `ngen_editor.*` has the panel that listens. `NgenPlan` and Unreal's `FNgenPlan` show the choices of `EnginePlan`, so change them together with Studio and the web page. A built engine is kept in the scene, because working out its loudness takes a second or two.

- `src/explain.inc` holds the words that explain each number, slider and choice, for people who learn from them. Studio (`explain()`) and the web page (`data-tip`, `src/web/explain.js`) both read them from there, so a new number or slider gets a line there. Torque and power below zero show as 0, and the explanation says what they really are.

- `src/themes.inc` holds the colours to pick from, for Studio (`theme->`) and the web page (`var(--...)` and `theme.`) alike. Dark is the default, and the red one stays as a choice (Jax, 2026-12-25). Never write a colour of the window anywhere else, and look at a new screen in Dark, Sand and Red. The *Panels* slider takes the panels from dark to light: `with_panels()` in `src/studio/themes.cpp` and `src/web/index.html` has the same sums, and keeps the text readable all along. The colours of the engine itself don't follow the theme.

- In a world with many cars only the sound costs anything, so `esim_set_heard(0)` skips it and the drivetrain goes on. `include/ngen/nearby.hpp` picks which cars are live (Always, Nearby, Never) for both the Godot node and the Unreal component. It may use nothing but the standard library, because the Unreal plugin takes it along.
- Nearby cars that aren't the player's get the light sound (`esim_set_light`, `Voice::light`): the same voice at half the rate, about 24000, brought back up by `Upsampler`, for a bit less than half the work. The player's own car (Always) keeps the full sound, sample by sample. Jax heard the first try as "very synthesized": big pipe cells had swallowed 5 dB of the engine's notes around 1000 Hz, and too much hiss hid that in the totals. So compare the gas alone (`Engine::listen()`) and not only the finished sound. That is why the light one has smaller cells (`fine`), scaled hiss, echoes as early as in the full one, and `Air` above 10 kHz. The V10 loses too much and always plays in full.

- `loops.*` and `sound_pack.*` make the zip of *Download sounds* (Studio, the web page and `ngen_cli --zip`). `CREDITS.txt` goes in only when recordings are heard, and has to name every CC BY one that is, so a new recording needs a line there.

- `engine_body.*` builds the outside of every engine as plain triangles, for the web page (`ngen_body`) and Studio alike. Units are bores, X is along the crank, +Z is the intake side. A preset without its own function there gets a plain outside made from its parts. Nothing copied from photos or badges goes in the repository.

### 3. Exact Physics & Unit Conventions (Do Not Mix Up)
- **Two `omega` conventions exist in the original Gunkride code:**
  - `live_core.cpp`: `omega` is **deg/s** (`rpm * 6.0f`). Rename/document clearly as `omega_deg_s`.
  - `engine.gd` (drivetrain): `omega` is **rad/s** (`rpm * TAU / 60.0f`). Name clearly as `omega_rad_s`.
- **Crank angle convention in `live_core.cpp`:**
  - `0°` = Firing TDC, `180°` = Power BDC, `360°` = Overlap TDC, `540°` = Intake BDC, `720°` = next Firing TDC.
  - Cylinder `y.at` is firing phase offset in `[0, 720)`.
  - `ivo/ivc/evo/evc` in `valves` use this exact `0..720°` cycle (e.g., `evo=128`, `evc=380`, `ivo=342`, `ivc=588`).
- **Recipe text units parsed by `live::Engine::load()`:**
  - `bore`, `stroke`: **metres**; `rod`: `conrod / stroke` ratio; `ratio`: compression ratio.
  - `vol <litres> <kelvin> <walls>`: parser multiplies by `1e-3f` to get `m^3`.
  - `air <pascals> <kelvin>`: fixed pressure boundary (`1e5f` = 1 bar abs).
  - `pipe <metres> <area_cm2> <kelvin> <rub> <soak> <endA> <endB>`: `area` is cm^2 (`* 1e-4f` internally), `MOST_CELLS = 256`, CFL `cell = 1000.0f * dt / 0.55f`.
  - `gap <volA> <volB> <closed_cm2> <open_cm2>`: cm^2.
  - `out <gain>`: open mouth radiation gain.
- **Rotary engines** (`block.rotors > 0`, `BlockSpec::set_rotors()`): each side of a rotor is one cylinder in `live_core`, so two rotors are six. Its cycle takes three turns of the shaft instead of two, so the recipe has `turns 0.6667` and `Engine::play()`/`listen()` scale the revs. Everything outside `live_core` counts turns of the real shaft. `valves` hold the port timing in shaft degrees / 1.5. `litres()` is what it pumps in two turns, `sold_litres()` what is on the badge.
- **Two strokes** (`block.two_stroke`): a cycle is 360 degrees (`EngineSpec::cycle()`), the gaps add up to that and `valves` hold the ports from 0 to 360. `litres()` is what it pumps in two turns, `sold_litres()` half of that. With `block.crankcase` above 0 it breathes through reeds and the room under its piston (`case`, `reed`, `ports` in the recipe), and 0 needs a blower. An expansion chamber is one `horn` pipe: joints between pipes cost pressure in these sums, so never build a chamber from pieces.
- **Brake in neutral**: in the C API it is a dyno's brake (`DriverInput::hold_nm`), which lets go at idle. Only `road_load_nm` can stall an engine in neutral.
- **Turbo**: Gunkride's comes on all at once, which gave the dyno a cliff that no real engine has. So with the CFD torque it builds up gradually and its wastegate gives way little by little (`Turbocharger::like_game` is false). With `TorqueMode::Preset` it stays exactly Gunkride's. The dyno's points are joined by `even_line.hpp`, which never goes past them; the web page's graph has the same sums.
- **Superchargers** (`TurboSpec::kind`): `Turbocharger::step_belt()` instead of `step()`. The pressure follows the revs, and what the belt takes comes off the torque in the drivetrain, not in the CFD curve. `TurboSound::blower()` makes the whine.

### 4. Dual Torque & Drivetrain Model (`src/core/drivetrain.*` + `cfd_dyno.*`)
- Port all 120 Hz mechanics from Gunkride (`reference/car/`):
  - `EngineBreathing` (`breathing.gd`), `Turbocharger` (`turbocharger.gd`), `Intercooler` (`intercooler.gd`), `AirAndFuel` (`air_and_fuel.gd`), `CarEngine` (`engine.gd`), `Clutch` (`clutch.gd`), `Gearbox` (`gearbox.gd`).
- Support two selectable torque/breathing modes in the 120 Hz sim:
  1. **CFD-Calibrated Mode (Default):** Whenever engine geometry/cams/pipes change, run a fast background `live::Engine` WOT + closed-throttle RPM sweep (`cfd_dyno`) to extract real 1D CFD indicated torque, pumping/engine-braking torque, and volumetric efficiency curve. The 120 Hz flywheel/turbo/clutch/gearbox uses that real curve.
  2. **Gunkride Preset Mode:** Uses `EngineBreathing` + `EnginePresets` math 1:1 for exact parity with Gunkride.
- Never block the 48 kHz audio thread on `cfd_dyno` sweeps or `Engine::load()`. Swap reloaded `live::Engine` instances safely via double-buffering / mutex outside the real-time mix callback.

---

## Phased Implementation Plan

### Phase 1 — Build System & `ngen_core` + `ngen_cli`
1. Wire up `CMakeLists.txt` + `CMakePresets.json` (`linux-release`, `windows-release`) and verify `./build.sh` builds both Linux and Windows `.exe`/`.dll`.
2. Add read-only `TelemetrySnapshot` extraction to `live_core.h/.cpp` (zero changes to `sample()`).
3. Implement `topology.hpp/.cpp`:
   - `EngineSpec` struct + JSON serialization (`nlohmann/json`)
   - Recipe generator matching `reference/recipes.py` (including `top` and `trim` loudness calibration in C++)
   - All **14 Gunkride presets** (`lunchia_dealta`, `bolbo_204`, `missin_primavera`, `missin_floral`, `sobaru_wrz`, `mishibishi_dancer`, `lunchia_stratoast`, `celery_gt_two`, `mister_two`, `porkchop_494`, `bread_bull`, `sheep_woolly`, `gunk`, `boss`).
4. Implement `drivetrain.hpp/.cpp` (120 Hz engine/turbo/intercooler/clutch/gearbox + `DynoBench` inertia & constant-RPM modes).
5. Implement `c_api.cpp` (`include/ngen/engine_sim.h`) and `src/cli/main.cpp` (`ngen_cli` dyno CSV + WAV export test).

### Phase 2 — `ngen_studio` Audio + Interactive Dyno
1. Set up `SDL2 + OpenGL3 + Dear ImGui + ImPlot + miniaudio`.
2. Implement low-latency `AudioWorker` (FTZ/DAZ `_mm_setcsr` + 32-sample control interpolation like `reference/ahead.cpp`).
3. Build interactive Driving & Dyno Deck:
   - Preset selector (all 14 engines + blank template)
   - Throttle / Brake / Clutch / Shifter (Manual & Auto), Ignition/Starter cranking, Antilag, Cold/Warm/Hot, Damage/Misfire, In-Cabin (`seat`) toggle
   - Live gauges (RPM, Boost bar, AFR, Manifold kPa, Coolant/Oil/Exhaust C, Effort/CPU load)
   - Live Torque (Nm) & Power (HP) dyno plots + Audio Waveform / FFT.

### Phase 3 — Visual Engine Builder, 2D Cutaway & Live CFD Pipe Waves
1. **Modular Part-Slot Editor (Side Panel):**
   - Block/Crank, Head/Valvetrain, Intake, Exhaust & Silencers, Turbo, ECU & Drivetrain, with educational tooltips explaining airflow, powerband, and sound effects.
2. **Animated 2D Cutaway + Pipe Schematic (Center Viewport via `ImDrawList`):**
   - Real-time pistons, crank pins, conrods, cam lobes/valve lifts, combustion flashes, and exhaust flame pops synced to crank angle.
   - Live pipe cells colored by pressure (`p`) and flow velocity (`u`) from `TelemetrySnapshot`.
   - Live P-V Diagram and `0–720°` Cylinder Pressure trace in ImPlot.
3. **Background `cfd_dyno` Sweep:** Auto-runs on edit, plots new Torque/HP against ghost curve of previous edit.

### Phase 4 — Game Engine Integrations & Exporters
1. Exporters inside `ngen_studio` & `ngen_cli`:
   - `.json` (`EngineSpec` + measured VE/torque table + drivetrain)
   - Seamless RPM-stepped `.wav` loops (on-gas / off-gas)
   - Back to Gunkride (`engines.py` class snippet, calibrated `recipe` string for `.tres`, fitted `EnginePresets` dictionary).
2. Verify `examples/minimal_c_host.c` compiles and links against `libngen_core.so` / `ngen_core.dll` cleanly.

---

## Verification Checklist
- Linux configure & build: `cmake --preset linux-release && cmake --build --preset linux-release`
- Windows MinGW cross-build: `cmake --preset windows-release && cmake --build --preset windows-release`
- CLI sanity test: `./build/linux-release/ngen_cli --preset sobaru_wrz --dyno --wav /tmp/wrz.wav` (non-NaN audio, expected rumble, plausible torque/HP curve).
