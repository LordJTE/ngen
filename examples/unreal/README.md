# Ngen in Unreal Engine 5

One component for a car, which makes the engine's sound and turns the wheels, and a light one for the sound of cars further
away. All of it is set up in the Details panel, without code or Blueprint nodes.

**Not tried in Unreal itself yet.** It is tested against stand-ins for Unreal's classes. If it doesn't compile in
your version, the error message is very welcome.

## Set up

1. Unpack `Ngen-Unreal.zip` in the `Plugins` folder of a C++ project, so that there is `Plugins/Ngen/Ngen.uplugin`.
   (A project with only Blueprints becomes one with **Tools > New C++ Class**.)
2. Open the project, and say yes when it asks to build the plugin.
3. Open the car's Blueprint, **Add** an **Ngen Engine** component, and pick an engine under **Preset**.

Press Play. If the car has Chaos' **Wheeled Vehicle Movement Component**, as those of the Vehicle template have, that is all: the engine takes
the pedals from there, switches off the one that Chaos has, and turns the wheels with **Affected By Engine**.

## Change everything in the Details

Rest the mouse on any setting to read what it does.

- **Engine Source** is one of the built in engines, one of your own, or one from Ngen Studio.
  - **My own**: open **My Engine**, choose the shape, cylinders, turbo, pipes and so on, and press **Build My Engine**.
  - **From Ngen Studio**: press *Copy as engine file* in Studio's *Parts* tab, and paste it into **Engine Text**.
- **Turbo Sound**, **Tyre Sound**, **Place** and the others are how it sounds.
- **Drives Vehicle** off leaves the pedals and the wheels to you.

## Drive with it yourself

For another kind of car, or your own way of driving, untick **Drives Vehicle**. With Chaos, also untick **Mechanical Sim Enabled** on the
**Vehicle Movement Component**. Then on every **Event Tick** of the car, in Blueprint:

- set **Throttle** of the Ngen component to the gas pedal, 0 to 1, and **Gear** to 1, or to -1 for reverse,
- call **Set Drive Torque** of the movement component for each driven wheel, with **Wheel Torque Nm** divided by
  how many of them there are.

The same in C++:

```cpp
Engine->Throttle = ThrottleInput;
Engine->Gear = 1;   // Forwards. It is an automatic from the start.
for (int32 Wheel : { 2, 3 })
	Movement->SetDriveTorque(Engine->WheelTorqueNm / 2, Wheel);
```

## An open world

The live sound is nearly all that a car costs, so a world full of cars can't have it everywhere. Give every car an
**Ngen Engine**, and choose under **Many cars** when it is heard live:

| **Live Sound** | |
|---|---|
| Always | For the car that the player drives. It is what you get if you change nothing |
| Near The Player | While the player is within **Live Distance**, 40 metres at first, and it is one of the nearest |
| Never | Only the player's car should be live |

At most 6 cars are live at once, the player's own among them. **Most Live Cars** on the player's car changes that. Together they take about
as much work as 3 or 4 with the full sound: only Always has that, and the ones near the player get a lighter one that is
nearly the same. The V10 is always at its full sound. When the player gets into another car, set its **Live Sound** to Always, and that
of the last one to Near The Player.

A car that isn't live drives on, and is silent unless it has loops.

## Loops for the cars further away

**Ngen Loops** plays short recordings of an engine, bent to its revs, and costs next to nothing.

1. Unpack `Ngen-Loops.zip` and drag the folder of one engine into the Content Browser. The sounds keep their names,
   such as `on_3000` and `off_3000`.
2. Add an **Ngen Loops** component to the car, drag it onto the **Ngen Engine** so that it is attached to it, and
   put all of those sounds in **Loops**: select them in the Content Browser, and use the arrow button or drag them
   onto the list.

That is all: it follows the engine, and the two fade over into each other. It gets quieter further away like the engine
does, unless you give it an **Attenuation** of its own. It also works without an engine: then set its **Rpm** and
**Throttle** on every tick.

`ngen_cli --preset porsche_944 --sound real --loops my_folder` makes them for an engine of your own, too: use `--plan`
or `--json` in place of `--preset`.

## Good to know

- **Engine Sound** picks the realistic sound, that of the game Gunkride, or the realistic one played through real
  recordings. **Recordings** is how much of those is heard. Both can change while it plays. With the recordings, name
  their makers in your game: they are in the plugin's `ThirdParty/ngen/LICENSE`.
- `Rpm`, `CurrentGear`, `BoostBar` and `ExhaustFlash` are for the gauges and flames.
- **Turbo Sound** is how loud the turbo whistles and lets its air out. 0 switches that off.
- **Screamer** gives a turbo engine a screamer pipe, which roars under full boost. 0, the usual, is without one.
- **Tyre Sound** and **Gear Sound** do the same for those. Set them to 0 if your game has its own. For
  squealing tyres, set **Tyre Slip** on every tick: from about 0.9 they start, and above 1 they slide.
- **Wind Sound** is the wind around the car, and off until you turn it up.
- **Place** picks a street, a parking garage or a tunnel for the sound with real recordings.
- For the sound to come from the car, give the component attenuation settings like any other sound.
- The simulation takes up to a third of a core, for the V10, and about half as much for most cars near the player. Only a few cars should be live at
  once, and Ngen Loops is for the others.

To make the plugin yourself, run `./build.sh` and then `examples/unreal/pack.sh`.
