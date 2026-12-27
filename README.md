# Ngen

An open-source engine simulator. It works out the gas in the cylinders and pipes of an engine, and
turns that into its sound, its torque and power, and the numbers a car game needs.

| Drive | Engine | Dyno | Tune |
|---|---|---|---|
| ![Rev counter, pistons and pedals](docs/drive.png) | ![The engine in 3D](docs/engine.png) | ![Torque and power curves](docs/dyno.png) | ![Sliders for the parts](docs/tune.png) |

- **Sound from the gas itself.** No recordings of engines: change the exhaust and it sounds different.
- **Looks like the real engine.** The outside of each car's engine in 3D: whole, cut open, or only the moving parts.
- **See it move.** The crankshaft, rods, pistons, valves and cams in 3D and slow motion, with each engine's own sizes, layout and timing.
- **A dyno.** Seventeen engines fitted to the published torque and power of the real car, and three made up.
- **Parts that matter.** Boost, compression, cams, intake length, exhaust and silencer, with the trade-offs of a real engine: long cams give up torque low down for power at the top, and too much compression with boost makes it knock.
- **A drivetrain.** Turbo lag, intercooler, clutch, manual and automatic gearbox, limiter, heat, stalling and damage, 120 times a second.
- **For any game.** One C header, and no window, graphics or audio device in the core.

## Get it

**[Play it in the browser](https://lordjte.github.io/ngen/)**, on a phone or a computer.

Everything else is under [Releases](../../releases/latest). Nothing has to be installed.

| | Download | Then |
|---|---|---|
| **Windows** | `Ngen-Windows.zip` | Unpack it and start **Ngen Studio.exe** |
| **Linux** | `Ngen-Linux.tar.gz` | Unpack it and start `ngen_studio` (needs SDL 2, which most systems have) |
| **Other cars in a game** | `Ngen-Loops.zip` | [Sounds that repeat](#use-it-in-a-game), for cars that are not simulated |
| **Phone, or any browser** | `Ngen-Phone.html` | Open the file in the browser. It works without internet |
| **Godot 4.8** | `Ngen-Godot-Addon.zip` | [Import it in Godot](examples/godot), and drag a car into your game. No script needed |
| **Godot 4.8, to try** | `Ngen-Godot.zip` | The demo: open it and press F5 |
| **Unreal Engine 5** | `Ngen-Unreal.zip` | [Put the plugin in your project](examples/unreal). Still has to be tried in Unreal itself |

![Ngen Studio](docs/studio.png)

The dots over the engine change the colours: dark, slate, forest, sand or red. The slider under them makes the panels darker or lighter. On the phone both are in *Tune*.

Arrows or WASD are the pedals, E and Q change gear, F switches the automatic, space is the handbrake, and R changes
between the realistic sound and that one played through a real pipe and street
with a slider for how much. A gamepad works too. On a phone, press the gas high up
for more of it.

**Build your own engine**, in the desktop app or on the phone page: pick *Your own engine* at the top of the list, or the *Build* tab, which is *Tune* on the phone. Choose the shape: in one row,
V, VR, W, flat, radial or rotary. Then the number of cylinders or rotors, petrol or diesel, four stroke or two stroke, bore, stroke, revs, a turbo, a supercharger (Roots,
screw or centrifugal) or trumpets, and the length of every kind of pipe. A two stroke with petrol breathes through its crankcase and can have expansion chambers, and one with diesel has a blower. A turbo can be small, big, a twin or a twin scroll, each with a lag and a whistle of its own, and its blow-off valve can be open, recirculating or left out. Press **BUILD**, and it plays a moment later and the dyno measures it. **Download sounds** then saves it as a zip of sounds for any game, see [below](#use-it-in-a-game). *Copy as engine file* in the *Parts* tab gives the text that Godot, Unreal and
`ngen_cli` can load. The *Health* tab breaks things, and the plots on the right show the pressure waves in the pipes.

Windows may warn that it doesn't know the app, because it isn't signed: **More info**, then **Run anyway**.

## Use it in a game

Build the library, include [`ngen/engine_sim.h`](include/ngen/engine_sim.h) and link `libngen_core.so` or `ngen_core.dll`:

```c
esim_handle_t *engine = esim_create(48000);
esim_load_preset(engine, "subaru_impreza_wrx");

/* In the game's loop */
esim_set_controls(engine, &controls);      /* pedals, gear and the speed of the car */
esim_step_physics(engine, delta);
esim_get_telemetry(engine, &now);          /* wheel_torque_nm drives the car, rpm the gauges */

/* In the audio callback, on its own thread */
esim_render_audio(engine, samples, count);
```

[`examples/minimal_c_host.c`](examples/minimal_c_host.c) is a whole program that does this. For
[Godot](examples/godot) and [Unreal](examples/unreal) it is one node or component, all set up in the editor without code.

![The demo in Godot](docs/godot.jpg)

One live engine takes roughly an eighth to a third of a core of a desktop computer, and nearly all of that is its sound.
In a big world, let only the player's car or the few nearest cars be live. `esim_set_heard(engine, 0)` silences one: it
drives on, at next to no cost. `esim_set_light(engine, 1)` gives one a lighter sound for less than half the work, which loses
little more than the very highest notes: good for every car but the player's own. [`ngen/nearby.hpp`](include/ngen/nearby.hpp) picks the nearest ones, and the Godot node
and the Unreal component have that [built in](examples/godot#an-open-world).

From further away, cars play loops. `Ngen-Loops.zip` has them for all engines: seamless pieces from idle to the limiter, on
and off the gas, with the revs in the name of the file. Play the two around the engine's revs, with the pitch at
`rpm / rpm of the file`, and fade from one to the other. In Godot the node `NgenLoops` does that, and in Unreal the component *Ngen Loops*.
**For an engine of your own**, or one that you tuned, press **Download sounds**: in the *Build* or *Sound* tab of the desktop
app, or in *Tune* on the phone. The zip has the same kind of loops with the sound, place and seat that you hear, and a
README. The realistic sound needs no credit in your game. The one with real recordings does, and then the text for it
is in `CREDITS.txt`. `ngen_cli --json my.json --sound real --zip my_sounds.zip` makes the same file.

## Build

Needs CMake 3.22 and a C++17 compiler on Linux, and SDL 2 for the desktop app. The Windows files are built there
too, with MinGW. `./release.sh` makes all the downloads, and `./build_web.sh` only the page.

```sh
cmake --preset linux-release && cmake --build --preset linux-release     # or ./build.sh for Windows as well
ctest --test-dir build/linux-release

./build/linux-release/ngen_cli --list
./build/linux-release/ngen_cli --preset subaru_impreza_wrx --dyno --wav wrx.wav
./build/linux-release/ngen_cli --preset nissan_laurel_c33 --export-json laurel.json     # change it, then --json laurel.json
```

## How real is it?

The sound and the gas come from a one-dimensional simulation, as real engine software uses, but a small one that
runs live. It can't do everything:

- The dyno measures a corrected copy of each engine. The corrections are fitted so that the peak torque and power come close to the real ones, and the curve between them is the simulation's.
- What the moving intake air adds, and how much knock costs, are standard rules of thumb on top of the gas sums. So are the choking of the intake valves at high revs and the warm, lazy air at low ones.
- The 19,000 rpm V10 is the least accurate, because its pipes are too short for the simulation. Its corrections were set by hand, and below 14,000 rpm it has more torque than the real one.
- The RX-7's rotary has real rotary volumes, port timing and firing: six rooms, each firing once in three turns of the shaft. The three rooms of a rotor share its ports through a small chamber, how wide the ports are is an estimate, and the gas leaks past no seals. The flame burns as in a piston engine, from one place instead of two plugs.
- The boost, valve timing and pipes of the C 180 Kompressor are estimates. Its intake camshaft can't turn while it runs, as the real one's does.
- The 200SX has the pipes of one real car, which has a wide exhaust that is not standard. They are matched to phone videos of it. Its power is the standard one, and its boost and rev limit are estimates.
- The 1969 Charger's 375 hp was measured the way they did it then, without the car's exhaust, fan and air cleaner. The dyno shows about 312 hp, because the maker gave a nearly identical engine both ways two years later: 370 and 305 hp. Its torque, pipes and shift points are estimates. The left tail pipe is louder, as if one stands next to it. In 3D its camshaft is drawn above the valves, but the real one lies in the block and moves them with rods.
- The sci-fi V8 is made up, for a game: 4.0 litres, two turbos at 3.2 bar, 14,000 rpm and about 3,500 hp. No such engine exists, and all of its numbers are invented.
- The Mini Cooper S is a rally car in the trim of BMC's own team. Its power is that of a 1275 which Downton tuned in 1965 with much the same parts, and its pipes, weight and rev limit are estimates. The real engine pulls the air for two cylinders through one shared port, which the simulation only imitates with uneven bangs.
- At the revs where a maker gives its torque and power, the engines come within about 6% of both. The revs of the peak itself can be further off, because most of these curves are flat there.
- In 3D, sizes, layout and timing come from the simulated engine. The outsides are drawn by hand from photos and descriptions, and simplified. The shapes of the moving parts are general ones.

The names of cars only say which engine each one is modelled after. Their makers have nothing to do with this.

## Where things are

| | |
|---|---|
| `src/core` | The engine, dyno, drivetrain and C interface |
| `src/cli` | `ngen_cli` |
| `src/studio`, `src/audio` | The desktop app |
| `src/godot`, `examples/godot` | The node for Godot, and its demo |
| `examples/unreal` | The plugin for Unreal |
| `src/web` | The page and its bridge to the core |
| `tests` | Tests for all of it |

The first engines and the drivetrain come from the game Gunkride.

[MIT license](LICENSE). The four short recordings behind the third sound have their own, see [CREDITS.md](CREDITS.md).
