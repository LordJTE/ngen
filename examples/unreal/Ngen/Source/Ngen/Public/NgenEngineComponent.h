#pragma once

#include "Components/SynthComponent.h"
#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"

#include "NgenEngineComponent.generated.h"

struct esim_handle;
namespace ngen { struct NearbyCar; }

UENUM(BlueprintType)
enum class ENgenSound : uint8
{
	Gunkride,
	Realistic,
	RealRecordings UMETA(DisplayName = "With real recordings")
};

UENUM(BlueprintType)
enum class ENgenPlace : uint8
{
	Street,
	ParkingGarage,
	Tunnel
};

UENUM(BlueprintType)
enum class ENgenLiveSound : uint8
{
	/** For the car that the player drives. Only this one has the full sound. */
	Always,
	/** While it is within Live Distance, and one of the nearest cars. Its sound is a lighter one that takes less than half the work. */
	NearThePlayer,
	/** It drives, but only its Ngen Loops are heard. */
	Never
};

UENUM(BlueprintType)
enum class ENgenEngineSource : uint8
{
	/** One of the built in engines. */
	Preset UMETA(DisplayName = "One of the built in"),
	/** One that you put together under My Engine. */
	Own UMETA(DisplayName = "My own"),
	/** What Ngen Studio copies with Copy as engine file. */
	Text UMETA(DisplayName = "From Ngen Studio")
};

// The names of these are in src/core/engine_plan.cpp, and NgenEngineComponent.cpp has them in the same order.
UENUM(BlueprintType)
enum class ENgenShape : uint8
{
	Inline UMETA(DisplayName = "In one row"),
	V45 UMETA(DisplayName = "V of 45 degrees"),
	V60 UMETA(DisplayName = "V of 60 degrees"),
	V72 UMETA(DisplayName = "V of 72 degrees"),
	V90 UMETA(DisplayName = "V of 90 degrees"),
	Narrow UMETA(DisplayName = "VR, a very narrow V"),
	W UMETA(DisplayName = "W, two narrow Vs"),
	Flat,
	Star UMETA(DisplayName = "Radial, a star"),
	Rotary UMETA(DisplayName = "Rotary (Wankel)")
};

UENUM(BlueprintType)
enum class ENgenFuel : uint8
{
	Petrol,
	Diesel
};

UENUM(BlueprintType)
enum class ENgenPorts : uint8
{
	Side UMETA(DisplayName = "Side: calm"),
	Bridge UMETA(DisplayName = "Bridge: lumpy idle"),
	Peripheral UMETA(DisplayName = "Peripheral: racing")
};

UENUM(BlueprintType)
enum class ENgenBreathing : uint8
{
	Airbox UMETA(DisplayName = "One throttle"),
	Trumpets UMETA(DisplayName = "A trumpet each"),
	Turbo,
	Roots UMETA(DisplayName = "Roots supercharger"),
	Screw UMETA(DisplayName = "Screw supercharger"),
	Centrifugal UMETA(DisplayName = "Centrifugal supercharger")
};

UENUM(BlueprintType)
enum class ENgenTurbo : uint8
{
	Fits UMETA(DisplayName = "One that fits"),
	Small,
	Big,
	Twin UMETA(DisplayName = "Twin turbo"),
	TwinScroll
};

UENUM(BlueprintType)
enum class ENgenValve : uint8
{
	Open,
	Recirculating,
	None UMETA(DisplayName = "None: flutters")
};

/** An engine of your own in a few choices. Everything else follows from them, and what can't be is put right. */
USTRUCT(BlueprintType)
struct NGEN_API FNgenPlan
{
	GENERATED_BODY()

	/** One row is simple and slim, and a V is shorter. The angle of a V also decides how evenly it fires. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen")
	ENgenShape Shape = ENgenShape::Inline;
	/** More of them fire more often, which is smoother and sounds higher. The nearest number that the shape can have counts. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen", meta = (ClampMin = 1, ClampMax = 16, EditCondition = "Shape != ENgenShape::Rotary", EditConditionHides))
	int32 Cylinders = 4;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen", meta = (ClampMin = 1, ClampMax = 4, EditCondition = "Shape == ENgenShape::Rotary", EditConditionHides))
	int32 Rotors = 2;
	/** Bigger ports let more air in at high revs, but idle lumpily. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen", meta = (EditCondition = "Shape == ENgenShape::Rotary", EditConditionHides))
	ENgenPorts Ports = ENgenPorts::Side;
	/** Diesel needs a high compression, pulls hard low down and can't rev high. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen", meta = (EditCondition = "Shape != ENgenShape::Rotary", EditConditionHides))
	ENgenFuel Fuel = ENgenFuel::Petrol;
	/** Fires at every turn, like old motorbikes. Not for a W, a radial or a rotary. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen", meta = (EditCondition = "Shape != ENgenShape::Rotary && Shape != ENgenShape::W && Shape != ENgenShape::Star", EditConditionHides))
	bool bTwoStroke = false;
	/** Only a V8 of 90 degrees: on burbles like American ones, and off screams like a Ferrari. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen", meta = (EditCondition = "Shape == ENgenShape::V90 && Cylinders == 8", EditConditionHides))
	bool bCrossPlane = true;
	/** How it gets its air. The last four push in more than it can suck. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen")
	ENgenBreathing Breathing = ENgenBreathing::Airbox;
	/** A small one is there early, and a big one makes you wait but breathes freely at high revs. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen", meta = (EditCondition = "Breathing == ENgenBreathing::Turbo", EditConditionHides))
	ENgenTurbo Turbo = ENgenTurbo::Fits;
	/** Where the squeezed air goes when you lift. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen", meta = (EditCondition = "Breathing == ENgenBreathing::Turbo", EditConditionHides))
	ENgenValve BlowOffValve = ENgenValve::Open;
	/** How hard the turbo or supercharger pushes. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen", meta = (ClampMin = 0.2, ClampMax = 2, EditCondition = "Breathing != ENgenBreathing::Airbox && Breathing != ENgenBreathing::Trumpets", EditConditionHides))
	float BoostBar = 0.8f;
	/** How wide the cylinders are. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen", meta = (ClampMin = 40, ClampMax = 140, EditCondition = "Shape != ENgenShape::Rotary", EditConditionHides))
	float BoreMm = 86;
	/** How far the pistons go. A long stroke pulls low down, but can't rev as high. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen", meta = (ClampMin = 35, ClampMax = 150, EditCondition = "Shape != ENgenShape::Rotary", EditConditionHides))
	float StrokeMm = 86;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen", meta = (ClampMin = 50, ClampMax = 100, EditCondition = "Shape == ENgenShape::Rotary", EditConditionHides))
	float RotorWidthMm = 80;
	/** Limited by how fast the pistons may go. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen", meta = (ClampMin = 1800, ClampMax = 20000))
	float RedlineRpm = 7000;
	/** Squeezes more work out of the same petrol. A diesel gets at least 14. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen", meta = (ClampMin = 6, ClampMax = 22))
	float Compression = 9.5f;
	/** Long ones fill the engine at low revs, short ones at high revs. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen", meta = (ClampMin = 5, ClampMax = 80))
	float IntakePipesCm = 32;
	/** Only a two stroke with petrol: the fat pipes on motorbikes, which give a lot of power within a narrow range of revs. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen", meta = (EditCondition = "bTwoStroke && Fuel == ENgenFuel::Petrol", EditConditionHides))
	bool bExpansionChambers = true;
	/** The share of the most revs that those are made for. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen", meta = (ClampMin = 0.5, ClampMax = 1.1, EditCondition = "bTwoStroke && bExpansionChambers", EditConditionHides))
	float ChambersMadeFor = 0.88f;
	/** The pipes from the engine to where they meet. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen", meta = (ClampMin = 10, ClampMax = 120))
	float HeadersCm = 45;
	/** Beside what fits its power. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen", meta = (ClampMin = 0.5, ClampMax = 2))
	float HeaderWidth = 1;
	/** Different lengths make the bangs arrive unevenly: the rumble of a Subaru. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen", meta = (ClampMin = 0, ClampMax = 1))
	float UnevenHeaders = 0.1f;
	/** One exhaust for each side of a V, a W or a flat engine. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen")
	bool bTwoExhausts = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen", meta = (ClampMin = 0.3, ClampMax = 4))
	float ExhaustM = 1.8f;
	/** Too narrow chokes it at high revs, and wide is louder. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen", meta = (ClampMin = 0.4, ClampMax = 2))
	float ExhaustWidth = 1;

	/** The same as text, the way that ngen_cli --plan reads it. */
	FString ToJson() const;
};

class UChaosWheeledVehicleMovementComponent;

/**
 * A car engine. Put it on the car, and it plays its own sound from where it sits. When the car has Chaos' Wheeled
 * Vehicle Movement Component it takes the pedals from there and turns the wheels. Else set the pedals each tick,
 * and give WheelTorqueNm to the driven wheels.
 */
UCLASS(ClassGroup = (Vehicles), meta = (BlueprintSpawnableComponent))
class NGEN_API UNgenEngineComponent : public USynthComponent
{
	GENERATED_BODY()

public:
	UNgenEngineComponent(const FObjectInitializer& ObjectInitializer);

	/** Where the engine comes from. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ngen")
	ENgenEngineSource EngineSource = ENgenEngineSource::Preset;
	/** One of the built in engines, such as subaru_impreza_wrx or nissan_laurel_c33. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ngen", meta = (GetOptions = "GetPresetNames", EditCondition = "EngineSource == ENgenEngineSource::Preset", EditConditionHides))
	FString Preset = TEXT("subaru_impreza_wrx");
	/** Change these, and press Build My Engine. Without that the game works it out each time it starts, which takes a second or two. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ngen", meta = (EditCondition = "EngineSource == ENgenEngineSource::Own", EditConditionHides))
	FNgenPlan MyEngine;
	/** In Ngen Studio, press Copy as engine file in the Parts tab, and paste it here. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ngen", meta = (MultiLine = true, EditCondition = "EngineSource == ENgenEngineSource::Text", EditConditionHides))
	FString EngineText;
	/** Works out My Engine, and keeps it, so that the game has it at once. */
	UFUNCTION(CallInEditor, Category = "Ngen")
	void BuildMyEngine();

	/** Takes the pedals from the car's Wheeled Vehicle Movement Component, switches off the engine in there, and turns the
	 * driven wheels. Does nothing for a car without one. Off lets you do it yourself, see the README. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ngen")
	bool bDrivesVehicle = true;
	/** Real recordings plays the realistic one through a real pipe and street. Credit their makers, see the plugin's LICENSE. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen")
	ENgenSound EngineSound = ENgenSound::Realistic;
	/** How much of the recordings is heard with that sound. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen", meta = (ClampMin = 0, ClampMax = 1))
	float Recordings = 1;
	/** Where those are heard. The echoes are those of a real place. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen")
	ENgenPlace Place = ENgenPlace::Street;
	/** How loud the turbo is beside the engine: its whistle, and the air it lets out. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen", meta = (ClampMin = 0, ClampMax = 1))
	float TurboSound = 0.6f;
	/** A screamer pipe: how loud the wastegate roars under full boost. 0 is without one. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen", meta = (ClampMin = 0, ClampMax = 1))
	float Screamer = 0;
	/** How loud the tyres are. 0 if your game has its own. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen", meta = (ClampMin = 0, ClampMax = 1))
	float TyreSound = 0.6f;
	/** How loud the gears whine and clunk. 0 if your game has its own. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen", meta = (ClampMin = 0, ClampMax = 1))
	float GearSound = 0.6f;
	/** How loud the wind around the car is. Usually off. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen", meta = (ClampMin = 0, ClampMax = 1))
	float WindSound = 0;

	// --- For a world with many cars. The live sound is nearly all that a car costs
	/** When it makes its live sound. Attach an Ngen Loops component to this one, and that is heard the rest of the time. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen|Many cars")
	ENgenLiveSound LiveSound = ENgenLiveSound::Always;
	/** How near the player has to be, in Unreal's own units. 4000 are 40 metres. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen|Many cars", meta = (ClampMin = 0, Units = "cm"))
	float LiveDistance = 4000;
	/** How many cars may be live at once, this one among them. The nearest ones win. Counts for the whole world, so it is only on the player's car. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ngen|Many cars", meta = (ClampMin = 1, EditCondition = "LiveSound == ENgenLiveSound::Always", EditConditionHides))
	int32 MostLiveCars = 6;
	/** How many cars may be live at once, the player's own among them. Usually 6. The nearest ones win. */
	UFUNCTION(BlueprintCallable, Category = "Ngen|Many cars")
	static void SetMostLive(int32 Cars);
	/** How much of the live sound is heard now, 0 to 1. */
	UFUNCTION(BlueprintPure, Category = "Ngen|Many cars")
	float GetLiveLoudness() const;
	/** The rest of it, for the loops. */
	float GetLoopsLoudness() const;

	// --- What the driver does
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen|Input", meta = (ClampMin = 0, ClampMax = 1))
	float Throttle = 0;
	/** Only for the engine's own dyno. The brakes of the car are the game's. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen|Input", meta = (ClampMin = 0, ClampMax = 1))
	float DynoBrake = 0;
	/** 1 is pressed. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen|Input", meta = (ClampMin = 0, ClampMax = 1))
	float ClutchPedal = 0;
	/** -1 is reverse and 0 neutral. An automatic only looks at which way, and picks the gear itself. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen|Input")
	int32 Gear = 0;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen|Input")
	bool bAutomatic = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen|Input")
	bool bHandbrake = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen|Input")
	bool bIgnition = true;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen|Input")
	bool bStarter = false;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen|Input")
	bool bAntilag = false;
	/** 0 is outside, 1 in the driver's seat. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen|Input", meta = (ClampMin = 0, ClampMax = 1))
	float InCabin = 0;
	/** 1 is a healthy engine, 0 a wreck. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen|Input", meta = (ClampMin = 0, ClampMax = 1))
	float Condition = 1;
	/** Takes the speed from the actor that it sits on. Off lets you set ForwardSpeedCmPerS yourself. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen|Input")
	bool bSpeedFromOwner = true;
	/** Unreal's own units, forwards. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen|Input")
	float ForwardSpeedCmPerS = 0;
	/** How much of their grip the tyres use, for their squeal. From about 0.9 they start, and above 1 they slide. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen|Input", meta = (ClampMin = 0))
	float TyreSlip = 0;

	// --- What the engine does
	/** Of all driven wheels together, in newton metres. Negative when the engine brakes. */
	UPROPERTY(BlueprintReadOnly, Category = "Ngen|Output")
	float WheelTorqueNm = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Ngen|Output")
	float Rpm = 0;
	/** What an automatic has picked, too. -1 is reverse and 0 neutral. */
	UPROPERTY(BlueprintReadOnly, Category = "Ngen|Output")
	int32 CurrentGear = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Ngen|Output")
	float BoostBar = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Ngen|Output")
	float CoolantC = 0;
	UPROPERTY(BlueprintReadOnly, Category = "Ngen|Output")
	bool bStalled = false;
	/** 0 to 1, for a flame at the exhaust. */
	UPROPERTY(BlueprintReadOnly, Category = "Ngen|Output")
	float ExhaustFlash = 0;

	/** Changes the engine while it runs. False when there is none with that name. */
	UFUNCTION(BlueprintCallable, Category = "Ngen")
	bool LoadPreset(const FString& Name);
	/** The names of all built in engines. */
	UFUNCTION(BlueprintCallable, Category = "Ngen")
	static TArray<FString> GetPresetNames();
	/** An engine that ngen_cli --export-json wrote. */
	UFUNCTION(BlueprintCallable, Category = "Ngen")
	bool LoadJson(const FString& Json);

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

protected:
	virtual bool Init(int32& SampleRate) override;
	virtual int32 OnGenerateAudio(float* OutAudio, int32 NumSamples) override;

private:
	bool Loaded(bool bFine);
	bool LoadPicked();
	void TakePedals();
	void TurnWheels();
	TWeakObjectPtr<UChaosWheeledVehicleMovementComponent> Vehicle;
	// What BuildMyEngine() found, and for which choices.
	UPROPERTY()
	FString Built;
	UPROPERTY()
	FString BuiltFrom;
	void ChooseSound(float DeltaTime);
	bool bHasEngine = false;
	bool bSounding = false;
	ngen::NearbyCar* Nearby = nullptr;
	// Held while a block is rendered, so that the engine can't be taken away under the audio thread.
	FCriticalSection Door;
	esim_handle* Handle = nullptr;
	ENgenSound PlayingSound = ENgenSound::Gunkride;
	ENgenPlace PlayingPlace = ENgenPlace::Street;
};
