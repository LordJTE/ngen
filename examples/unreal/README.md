# Ngen in Unreal Engine 5

One component for a car: it makes the engine's sound, and says what torque reaches the wheels.

**Not tried in Unreal yet.** Its logic is tested outside of it, against stand-ins for Unreal's classes. If it
doesn't compile in your version, the error message is very welcome.

1. Run `./build.sh` and then `examples/unreal/pack.sh`. That makes `build/unreal/Ngen`, with the libraries for Windows and Linux in it.
2. Copy that folder to `Plugins/Ngen` of a C++ project, and build the project.
3. Add **Ngen Engine Component** to the car and pick a preset, such as `subaru_impreza_wrx`.
4. Each tick, before the wheels are updated:

```cpp
Engine->Throttle = ThrottleInput;
Engine->Gear = 1;              // Forwards, as it is an automatic from the start.
Engine->ForwardSpeedCmPerS = GetActorTransform().InverseTransformVectorNoScale(GetVelocity()).X;

// With Chaos Vehicles: its own engine and gearbox off, and the torque of this one on the driven wheels.
// Movement->bMechanicalSimEnabled = false;
for (int32 Wheel : { 2, 3 })
	Movement->SetDriveTorque(Engine->WheelTorqueNm / 2, Wheel);
```

`Rpm`, `BoostBar` and `ExhaustFlash` are for the gauges and flames. For the sound to come from the car, give the
component attenuation settings like any other sound.

The simulation takes a good part of a core, so use it for the player's car. For the others, `ngen_cli --wav` makes recordings.
