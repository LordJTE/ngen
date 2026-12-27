#include "NgenLoopsComponent.h"

#include "Components/AudioComponent.h"
#include "GameFramework/Actor.h"
#include "NgenEngineComponent.h"
#include "Sound/SoundAttenuation.h"
#include "Sound/SoundWave.h"

UNgenLoopsComponent::UNgenLoopsComponent(const FObjectInitializer& ObjectInitializer) : Super(ObjectInitializer)
{
	PrimaryComponentTick.bCanEverTick = true;
}

void UNgenLoopsComponent::BeginPlay()
{
	Super::BeginPlay();
	MakePlayers();
}

void UNgenLoopsComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	RemovePlayers();
	Super::EndPlay(Reason);
}

void UNgenLoopsComponent::SetLoops(const TArray<USoundWave*>& NewLoops)
{
	Loops.Reset();
	for (USoundWave* Loop : NewLoops)
		Loops.Add(Loop);
	if (HasBegunPlay())
		MakePlayers();
}

// The one that it is attached to, or none.
const UNgenEngineComponent* UNgenLoopsComponent::Engine() const
{
	return Cast<UNgenEngineComponent>(GetAttachParent());
}

void UNgenLoopsComponent::RemovePlayers()
{
	for (UAudioComponent* Player : Players)
		if (Player)
		{
			Player->Stop();
			Player->DestroyComponent();
		}
	Players.Reset();
	PlayerRpm.Reset();
	WithGas = 0;
}

void UNgenLoopsComponent::MakePlayers()
{
	RemovePlayers();
	struct FFound
	{
		USoundWave* Sound;
		float Rpm;
	};
	for (const bool bGas : { true, false })
	{
		const TCHAR* Start = bGas ? TEXT("on_") : TEXT("off_");
		TArray<FFound> Row;
		for (USoundWave* Loop : Loops)
		{
			const FString Name = Loop ? Loop->GetName() : FString();
			if (!Name.StartsWith(Start))
				continue;
			const float Own = FCString::Atof(*Name.RightChop(FCString::Strlen(Start)));
			if (Own > 0)
				Row.Add({ Loop, Own });
		}
		Row.Sort([](const FFound& A, const FFound& B) { return A.Rpm < B.Rpm; });
		for (const FFound& Found : Row)
		{
			Found.Sound->bLooping = true;
			UAudioComponent* Player = NewObject<UAudioComponent>(GetOwner());
			Player->bAutoActivate = false;
			Player->bAutoDestroy = false;
			Player->AttenuationSettings = Attenuation;
			if (const UNgenEngineComponent* Live = Engine(); Live && !Attenuation)
			{
				Player->AttenuationSettings = Live->AttenuationSettings;
				Player->bOverrideAttenuation = Live->bOverrideAttenuation;
				Player->AttenuationOverrides = Live->AttenuationOverrides;
			}
			Player->SetupAttachment(this);
			Player->SetSound(Found.Sound);
			Player->RegisterComponent();
			Players.Add(Player);
			PlayerRpm.Add(Found.Rpm);
		}
		if (bGas)
			WithGas = Players.Num();
	}
	if (Players.Num() == 0)
		UE_LOG(LogTemp, Warning, TEXT("Ngen: no loops named like on_3000 or off_3000"));
}

void UNgenLoopsComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	float Share = 1;
	if (const UNgenEngineComponent* Live = Engine())
	{
		Rpm = Live->Rpm;
		Throttle = Live->Throttle;
		Share = Live->GetLoopsLoudness();
	}
	Gas = FMath::Lerp(Gas, FMath::Clamp(Throttle, 0.0f, 1.0f), 1 - FMath::Exp(-DeltaTime * 14));
	Mix(0, WithGas, FMath::Sin(Gas * HALF_PI) * Share);
	Mix(WithGas, Players.Num(), FMath::Cos(Gas * HALF_PI) * Share);
}

// The two loops around these revs share the sound. The others rest, also a second one for the same revs.
void UNgenLoopsComponent::Mix(int32 First, int32 End, float Share)
{
	for (int32 i = First; i < End; i++)
	{
		UAudioComponent* Player = Players[i];
		if (!Player)
			continue;
		const float Own = PlayerRpm[i];
		float Loud = 1;
		if (Rpm <= Own && i > First)
			Loud = (Rpm - PlayerRpm[i - 1]) / FMath::Max(Own - PlayerRpm[i - 1], 0.001f);
		else if (Rpm > Own && i + 1 < End)
			Loud = (PlayerRpm[i + 1] - Rpm) / FMath::Max(PlayerRpm[i + 1] - Own, 0.001f);
		Loud = FMath::Sin(FMath::Clamp(Loud, 0.0f, 1.0f) * HALF_PI) * Share;
		// A standing engine is silent.
		Loud *= FMath::Clamp((Rpm - 100) / 300, 0.0f, 1.0f);
		if (Loud < 0.01f)
		{
			if (Player->IsPlaying())
				Player->Stop();
			continue;
		}
		Player->SetVolumeMultiplier(Loud * Volume);
		Player->SetPitchMultiplier(FMath::Clamp(Rpm / Own, 0.1f, 4.0f));
		if (!Player->IsPlaying())
			Player->Play(FMath::FRand() * Player->Sound->GetDuration());
	}
}
