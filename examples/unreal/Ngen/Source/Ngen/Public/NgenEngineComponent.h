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

/**
 * A car engine. Put it on the car, set the pedals each tick, and give WheelTorqueNm to the driven
 * wheels. It plays its own sound from where it sits.
 */
UCLASS(ClassGroup = (Vehicles), meta = (BlueprintSpawnableComponent))
class NGEN_API UNgenEngineComponent : public USynthComponent
{
	GENERATED_BODY()

public:
	UNgenEngineComponent(const FObjectInitializer& ObjectInitializer);

	/** One of the built in engines, such as subaru_impreza_wrx or nissan_laurel_c33. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ngen", meta = (GetOptions = "GetPresetNames"))
	FString Preset = TEXT("subaru_impreza_wrx");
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
