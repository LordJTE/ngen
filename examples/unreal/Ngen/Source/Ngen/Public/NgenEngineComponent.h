#pragma once

#include "Components/SynthComponent.h"
#include "CoreMinimal.h"
#include "HAL/CriticalSection.h"

#include "NgenEngineComponent.generated.h"

struct esim_handle;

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
	/** Closer to a real car, for a little more work. Off sounds like the game Gunkride. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen")
	bool bRealisticSound = true;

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
	// Held while a block is rendered, so that the engine can't be taken away under the audio thread.
	FCriticalSection Door;
	esim_handle* Handle = nullptr;
	bool bSoundsRealistic = false;
};
