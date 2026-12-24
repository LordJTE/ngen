# Ngen in Unreal Engine 5

One component for a car: it makes the engine's sound, and says what torque reaches the wheels.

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

## Good to know

- **Engine Sound** picks the realistic sound, that of the game Gunkride, or the realistic one played through real
  recordings. **Recordings** is how much of those is heard. Both can change while it plays. With the recordings, name
  their makers in your game: they are in the plugin's `ThirdParty/ngen/LICENSE`.
- `Rpm`, `CurrentGear`, `BoostBar` and `ExhaustFlash` are for the gauges and flames.
- **Turbo Sound** is how loud the turbo whistles and lets its air out. 0 switches that off.
- For the sound to come from the car, give the component attenuation settings like any other sound.
- The simulation takes up to two thirds of a core, for the V10. Use it for the player's car, and recordings of
  `ngen_cli --wav` for the others.

To make the plugin yourself, run `./build.sh` and then `examples/unreal/pack.sh`.
