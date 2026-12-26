# Ngen in Unreal Engine 5

One component for the player's car, which makes the engine's sound and says what torque reaches the wheels, and
a light one for the sound of all the other cars.

**Not tried in Unreal itself yet.** It is tested against stand-ins for Unreal's classes. If it doesn't compile in
your version, the error message is very welcome.

## Set up

1. Unpack `Ngen-Unreal.zip` in the `Plugins` folder of a C++ project, so that there is `Plugins/Ngen/Ngen.uplugin`.
   (A project with only Blueprints becomes one with **Tools > New C++ Class**.)
2. Open the project, and say yes when it asks to build the plugin.
3. Open the car's Blueprint, **Add** an **Ngen Engine** component, and pick an engine under **Preset**.

Press Play, and it idles. The speed of the car it reads by itself.

## Drive with it

Turn off Chaos' own engine: on the **Vehicle Movement Component**, untick **Mechanical Sim Enabled**. Then on every
**Event Tick** of the car, in Blueprint:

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

## The other cars

**Ngen Loops** plays short recordings of an engine, bent to its revs, and costs next to nothing.

1. Unpack `Ngen-Loops.zip` and drag the folder of one engine into the Content Browser. The sounds keep their names,
   such as `on_3000` and `off_3000`.
2. Add an **Ngen Loops** component to the car, and put all of those sounds in **Loops**: select them in the Content
   Browser, and use the arrow button or drag them onto the list.
3. Give it an **Attenuation**, so that it gets quieter further away.
4. On every tick, set **Rpm** and **Throttle**.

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
- The simulation takes up to a third of a core, for the V10. Use it for the player's car, and Ngen Loops for
  the others.

To make the plugin yourself, run `./build.sh` and then `examples/unreal/pack.sh`.
