# Ngen

An open-source engine simulator. It works out the gas in the cylinders and pipes of an engine, and
turns that into its sound, its torque and power, and the numbers a car game needs.

| Drive | Engine | Dyno | Tune |
|---|---|---|---|
| ![Rev counter, pistons and pedals](docs/drive.png) | ![The moving parts in 3D](docs/engine.png) | ![Torque and power curves](docs/dyno.png) | ![Sliders for the parts](docs/tune.png) |

- **Sound from the gas itself.** No recordings: change the exhaust and it sounds different.
- **See it move.** The crankshaft, rods, pistons, valves and cams in 3D and slow motion, with each engine's own sizes, layout and timing.
- **A dyno.** Twelve engines fitted to the published torque and power of the real car, and two made up.
- **Parts that matter.** Boost, compression, cams, intake length, exhaust and silencer, with the trade-offs of a real engine: long cams give up torque low down for power at the top, and too much compression with boost makes it knock.
- **A drivetrain.** Turbo lag, intercooler, clutch, manual and automatic gearbox, limiter, heat, stalling and damage, 120 times a second.
- **For any game.** One C header, and no window, graphics or audio device in the core.

## Try it

Download [`ngen.html`](ngen.html) (the button with the arrow, "Download raw file") and open it in a browser. It is
one file with everything in it, for phones and computers, and needs no internet.

To build it yourself:

```sh
export EMSDK=/path/to/emsdk     # https://emscripten.org/docs/getting_started/downloads.html
./build_web.sh                  # makes build/web/ngen.html, and copies it to ngen.html
```

Press the gas high up for more of it. On a keyboard the arrows are the pedals, and Q and E change gear.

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

[`examples/minimal_c_host.c`](examples/minimal_c_host.c) is a whole program that does this. For Unreal Engine 5 there
is a [component to start from](examples/unreal), which still has to be tried in Unreal itself.

One engine takes roughly a quarter to half of a core of a desktop computer, so simulate the player's car and
use recorded loops for the others: `ngen_cli --wav` makes sound files.

## Build

Needs CMake 3.22 and a C++17 compiler on Linux. The Windows files are built there too, with MinGW.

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
- What the moving intake air adds, and how much knock costs, are standard rules of thumb on top of the gas sums.
- The 19,000 rpm V10 is the least accurate, because its pipes are too short for the simulation. Its corrections were set by hand.
- Most engines have their peak power at higher revs than the real ones.
- In 3D, sizes, layout and timing come from the simulated engine. The shapes of the parts are general ones, and the block is left out.

The names of cars only say which engine each one is modelled after. Their makers have nothing to do with this.

## Where things are

| | |
|---|---|
| `src/core` | The engine, dyno, drivetrain and C interface |
| `src/cli` | `ngen_cli` |
| `src/web` | The page and its bridge to the core |
| `tests` | Tests for all of it |

A desktop studio with an engine builder is planned. The first engines and the drivetrain come from the game Gunkride.

[MIT license](LICENSE). The four short recordings behind the third sound have their own, see [CREDITS.md](CREDITS.md).
