#pragma once

#include "Components/SceneComponent.h"
#include "CoreMinimal.h"

#include "NgenLoopsComponent.generated.h"

class UAudioComponent;
class USoundAttenuation;
class USoundWave;

/**
 * The sound of a car that is not simulated: loops from Ngen-Loops.zip or `ngen_cli --loops`, bent to the
 * revs. Costs next to nothing, so it is for all the cars around the player's.
 */
UCLASS(ClassGroup = (Vehicles), meta = (BlueprintSpawnableComponent))
class NGEN_API UNgenLoopsComponent : public USceneComponent
{
	GENERATED_BODY()

public:
	UNgenLoopsComponent(const FObjectInitializer& ObjectInitializer);

	/** All loops of one engine. They have to keep their names, such as on_3000 and off_3000. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ngen")
	TArray<TObjectPtr<USoundWave>> Loops;
	/** How it gets quieter further away. */
	UPROPERTY(EditAnywhere, BlueprintReadOnly, Category = "Ngen")
	TObjectPtr<USoundAttenuation> Attenuation;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen", meta = (ClampMin = 0))
	float Volume = 1;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen")
	float Rpm = 900;
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "Ngen", meta = (ClampMin = 0, ClampMax = 1))
	float Throttle = 0;

	/** Changes the engine while the game runs. */
	UFUNCTION(BlueprintCallable, Category = "Ngen")
	void SetLoops(const TArray<USoundWave*>& NewLoops);

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type Reason) override;
	virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction) override;

private:
	void MakePlayers();
	void RemovePlayers();
	void Mix(int32 First, int32 End, float Share);

	// From low to high revs: first those with gas, then those without.
	UPROPERTY(Transient)
	TArray<TObjectPtr<UAudioComponent>> Players;
	TArray<float> PlayerRpm;
	int32 WithGas = 0;
	float Gas = 0;
};
