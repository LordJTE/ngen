# Ngen in Godot 4.8

One node for a car: it makes the engine's sound, and turns the wheels. There is a demo to drive in.

## Try the demo

Unpack `Ngen-Godot.zip`, open its `project.godot` in Godot, and press **F5**. Arrows or WASD drive, and a gamepad
works too. The list in the corner has all 19 engines.

## In your own game

1. Copy the folder `addons/ngen` into your project, and open the project again.
2. Add an **NgenEngine** node to your `VehicleBody3D`, and pick a **Preset**.
3. Hand it the pedals:

```gdscript
@onready var engine: NgenEngine = $NgenEngine

func _physics_process(_delta: float) -> void:
	engine.throttle = Input.get_action_strength("gas")
	engine.gear = 1   # Forwards, and -1 is reverse. It is an automatic from the start.
```

That is all. It reads the speed of the car, and sets its `engine_force` for the wheels with **Use As Traction**. The
front of the car has to be on its +Z side, as Godot's vehicles have it. The brakes and the steering stay yours.

For another kind of car, turn off **Drives Vehicle**, set `speed` in metres per second, and use `wheel_torque`. Set `tyre_slip`
too if you want the tyres to squeal: from about 0.9 they start, and above 1 they slide.

| | |
|---|---|
| To set | `preset`, `sound` (0 Gunkride, 1 realistic, 2 with real recordings), `recordings` (how much of them, 0 to 1), `place` (where those are heard: 0 a street, 1 a parking garage, 2 a tunnel), `turbo_sound` (how loud it is, 0 to 1), `screamer` (a screamer pipe that roars at full boost, 0 to 1; off at 0, which is the usual), `tyre_sound` and `gear_sound` (the same for those; 0 if your game has its own), `wind_sound` (off at 0, which is the usual), `throttle`, `clutch`, `gear`, `automatic`, `handbrake`, `ignition`, `starter`, `antilag`, `in_cabin`, `condition` |
| To read | `rpm`, `current_gear`, `boost`, `torque`, `wheel_torque`, `coolant`, `afr`, `exhaust_flash`, `stalled` |
| To call | `NgenEngine.get_presets()`, `get_info()`, `get_dyno()`, `get_cylinders()`, `get_json()`, `tune_json()`, `load_json()`, `restart()` |

## The other cars

Simulate the player's car, and give the others an **NgenLoops** node. Copy an engine's folder out of `Ngen-Loops.zip`
into your project, pick it as **Folder**, and set `rpm` and `throttle`. It costs next to nothing.

## Good to know

It is made for and tested in Godot 4.8. The addon by itself still loads in 4.3 and later, but the demo doesn't.

It is an `AudioStreamPlayer3D`, so the volume, distance and bus work as always. Windows and Linux with 64 bits are
in the download. The simulation takes up to a third of a core, for the V10, so use it for the player's car.

To make the addon yourself, run `./release.sh`.
