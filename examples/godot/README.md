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
| To set | `preset`, `sound` (0 Gunkride, 1 realistic, 2 with real recordings), `recordings` (how much of them, 0 to 1), `place` (where those are heard: 0 a street, 1 a parking garage, 2 a tunnel), `turbo_sound` (how loud it is, 0 to 1), `screamer` (a screamer pipe that roars at full boost, 0 to 1; off at 0, which is the usual), `tyre_sound` and `gear_sound` (the same for those; 0 if your game has its own), `wind_sound` (off at 0, which is the usual), `throttle`, `clutch`, `gear`, `automatic`, `handbrake`, `ignition`, `starter`, `antilag`, `in_cabin`, `condition`, `live_sound` and `live_distance` ([for many cars](#an-open-world)) |
| To read | `rpm`, `current_gear`, `boost`, `torque`, `wheel_torque`, `coolant`, `afr`, `exhaust_flash`, `stalled`, `live_loudness` (how much of the live sound is heard), `player_distance` |
| To call | `NgenEngine.get_presets()`, `get_info()`, `get_dyno()`, `get_cylinders()`, `get_json()`, `tune_json()`, `load_json()`, `restart()`, `NgenEngine.set_most_live()` |

## An open world

The live sound is nearly all that a car costs, so a world full of cars can't have it everywhere. Give every car an
**NgenEngine**, and choose under **Many cars** when it is heard live:

| **Live Sound** | |
|---|---|
| Always | For the car that the player drives. It is what you get if you change nothing |
| Near the player | While the camera is within **Live Distance**, 40 metres at first, and it is one of the nearest |
| Never | Only the player's car should be live |

At most 6 cars are live at once, the player's own among them. `NgenEngine.set_most_live(3)` changes that. Together they
take about as much work as 3 with the full sound: only **Always** has that, and the ones near the player get a lighter
one, which loses little more than the very highest notes. When the player gets into another car, set its `live_sound`
to 0, and that of the last one to 1.

**For the sound from further away**, add an **NgenLoops** node as a child of the NgenEngine. Copy the engine's folder out
of `Ngen-Loops.zip` into your project, and pick it as **Folder**. It follows the engine by itself, and the two fade over
into each other. Without one, a car is silent when it isn't live. It drives on either way.

Cars that your game moves without a `VehicleBody3D` need **Drives Vehicle** off, `gear = 1`, and `speed` and `throttle`
on every step. The revs and gears follow from those. The cars beside the airfield in the demo work like this, see
`demo/traffic.gd`.

An NgenLoops node also works without an engine: then set `rpm` and `throttle` yourself.

## Good to know

It is made for and tested in Godot 4.8. The addon by itself still loads in 4.3 and later, but the demo doesn't.

It is an `AudioStreamPlayer3D`, so the volume, distance and bus work as always. Windows and Linux with 64 bits are
in the download. The simulation takes up to a third of a core, for the V10, and less than half of
that for a car near the player, so only a few cars should be live at once.

To make the addon yourself, run `./release.sh`.
