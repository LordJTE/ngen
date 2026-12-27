# Ngen in Godot 4.8

One node for a car: it makes the engine's sound, and drives it. All of it is set up in the inspector, without a script.

![The settings in Godot's inspector](../../docs/godot-inspector.png)

## Put it in your game

1. Download `Ngen-Godot-Addon.zip`. In Godot, open **Asset Store** at the top (**AssetLib** before 4.8), press **Import...**, pick the zip
   and press **Install**. Or unpack it yourself, so that your project has `addons/ngen`. There is nothing to switch on, and no restart. If the
   node isn't in the list yet, open the project again.
2. **For a car that is ready**, drag `addons/ngen/car/player_car.tscn` into your scene and press play. It has wheels, a
   camera and a rev counter, and only needs a ground with a collision shape. `car.tscn` beside it is the car alone.
3. **For your own car**, add an **NgenEngine** node right under its `VehicleBody3D`, and turn on **Player Drives**.

A yellow triangle beside the node says what is missing, such as wheels that aren't driven. The front of the car has to be on its
+Z side, as Godot's vehicles have it.

## Change everything in the inspector

Rest the mouse on any setting to read what it does.

- **Listen**, at the top, plays the engine right there, with the slider as its gas. Under it are its power and torque.
- **Engine Source** is one of the built in engines, one of your own, or a file from Ngen Studio.
  - **My own**: click the box beside **Own Engine**, choose the shape, cylinders, turbo, pipes and so on, and press **BUILD**.
    Save it with the arrow beside it to use it for more cars.
  - **An engine file**: in Studio's *Parts* tab press *Copy as engine file*, paste that into a file such as `my_engine.json` in
    your project, and drag it onto **Engine File**.
- **Player Drives** steers, brakes and shifts. Arrows or WASD, Space for the handbrake, E and Q for the gears, F for the automatic, or
  a gamepad. Under **Player** are the steering, the brakes, how far the handbrake slides, and **Keys** to use your own actions from the Input Map.
- **Exhaust Flame** takes particles, which then burn when the engine pops.
- **Sound** is how loud each part is, and where the car is: a street, a parking garage or a tunnel.

**NgenCamera** follows a car, with C for the driver's seat, and **NgenGauge** is the rev counter. Both only have to know which car
or engine.

## Try the demo

Unpack `Ngen-Godot.zip`, open its `project.godot` in Godot, and press **F5**. The list in the corner has all 20 engines.

## With a script

For your own controls or an AI, leave **Player Drives** off and hand it the pedals. The brakes and the steering are then yours:

```gdscript
@onready var engine: NgenEngine = $NgenEngine

func _physics_process(_delta: float) -> void:
	engine.throttle = Input.get_action_strength("gas")
	engine.gear = 1   # Forwards, and -1 is reverse. It is an automatic from the start.
```

It reads the speed of the car, and sets its `engine_force` for the wheels with **Use As Traction**. For another kind of car, turn off
**Drives Vehicle**, set `speed` in metres per second, and use `wheel_torque`. Set `tyre_slip` too if you want the tyres to squeal: from about
0.9 they start, and above 1 they slide.

| | |
|---|---|
| To set | All that is in the inspector, by the same names, and `speed` and `tyre_slip` |
| To read | `rpm`, `current_gear`, `boost`, `torque`, `wheel_torque`, `coolant`, `afr`, `exhaust_flash`, `stalled`, `live_loudness` (how much of the live sound is heard), `player_distance` |
| To call | `NgenEngine.get_presets()`, `get_info()`, `get_dyno()`, `get_cylinders()`, `get_json()`, `tune_json()`, `load_json()`, `restart()`, `NgenEngine.set_most_live()`, and `build()` of an `NgenPlan`, which is an engine of your own |

## An open world

The live sound is nearly all that a car costs, so a world full of cars can't have it everywhere. Give every car an
**NgenEngine**, and choose under **Many cars** when it is heard live:

| **Live Sound** | |
|---|---|
| Always | For the car that the player drives. It is what you get if you change nothing |
| Near the player | While the camera is within **Live Distance**, 40 metres at first, and it is one of the nearest |
| Never | Only the player's car should be live |

At most 6 cars are live at once, the player's own among them. **Project Settings > Audio > Ngen** changes that. Together they
take about as much work as 3 or 4 with the full sound: only **Always** has that, and the ones near the player get a lighter
one that is nearly the same. The V10 is always at its full sound. When the player gets into another car, set its `live_sound`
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
in the download. The simulation takes up to a third of a core, for the V10, and about half as
much for most cars near the player, so only a few cars should be live at once.

To make the addon yourself, run `./release.sh`.
