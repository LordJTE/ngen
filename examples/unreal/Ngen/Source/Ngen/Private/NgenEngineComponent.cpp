#include "NgenEngineComponent.h"

#include "ChaosVehicleWheel.h"
#include "ChaosWheeledVehicleMovementComponent.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformProcess.h"
#include "Interfaces/IPluginManager.h"
#include "Misc/Paths.h"
#include "Misc/ScopeLock.h"
#include "Modules/ModuleManager.h"

// Unreal calls what this module exports NGEN_API, and so does Ngen's own header.
#pragma push_macro("NGEN_API")
#undef NGEN_API
#include "ngen/engine_sim.h"
#include "ngen/nearby.hpp"
#undef NGEN_API
#pragma pop_macro("NGEN_API")

namespace
{
	constexpr int32 Rate = 48000;

	// All cars of each world, because the editor can play in several at once. Only the game's thread comes here.
	TMap<const UWorld*, ngen::NearbyCars> Worlds;
	int32 MostLive = 6;

	// Ngen's functions, found by name in the library. The Windows one comes from another compiler than
	// Unreal's, which only matters when linking.
	struct FNgenLibrary
	{
		void* Module = nullptr;
		decltype(&esim_create) Create = nullptr;
		decltype(&esim_destroy) Destroy = nullptr;
		decltype(&esim_load_preset) LoadPreset = nullptr;
		decltype(&esim_load_json) LoadJson = nullptr;
		decltype(&esim_load_plan) LoadPlan = nullptr;
		decltype(&esim_get_json) GetJson = nullptr;
		decltype(&esim_set_controls) SetControls = nullptr;
		decltype(&esim_step_physics) StepPhysics = nullptr;
		decltype(&esim_render_audio) RenderAudio = nullptr;
		decltype(&esim_get_telemetry) GetTelemetry = nullptr;
		decltype(&esim_get_gear) GetGear = nullptr;
		decltype(&esim_set_sound) SetSound = nullptr;
		decltype(&esim_set_recordings) SetRecordings = nullptr;
		decltype(&esim_set_turbo_sound) SetTurboSound = nullptr;
		decltype(&esim_set_screamer) SetScreamer = nullptr;
		decltype(&esim_set_tyre_sound) SetTyreSound = nullptr;
		decltype(&esim_set_gear_sound) SetGearSound = nullptr;
		decltype(&esim_set_wind_sound) SetWindSound = nullptr;
		decltype(&esim_set_tyre_slip) SetTyreSlip = nullptr;
		decltype(&esim_set_place) SetPlace = nullptr;
		decltype(&esim_set_heard) SetHeard = nullptr;
		decltype(&esim_set_light) SetLight = nullptr;
		decltype(&esim_preset_count) PresetCount = nullptr;
		decltype(&esim_preset_name) PresetName = nullptr;

		template <class T>
		bool Find(T& To, const TCHAR* Name)
		{
			To = reinterpret_cast<T>(FPlatformProcess::GetDllExport(Module, Name));
			return To != nullptr;
		}

		bool Load()
		{
			const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("Ngen"));
			if (!Plugin.IsValid())
				return false;
#if PLATFORM_WINDOWS
			const TCHAR* File = TEXT("ThirdParty/ngen/ngen_core.dll");
#else
			const TCHAR* File = TEXT("ThirdParty/ngen/libngen_core.so");
#endif
			Module = FPlatformProcess::GetDllHandle(*FPaths::Combine(Plugin->GetBaseDir(), File));
			return Module && Find(Create, TEXT("esim_create")) && Find(Destroy, TEXT("esim_destroy")) && Find(LoadPreset, TEXT("esim_load_preset"))
				&& Find(LoadJson, TEXT("esim_load_json")) && Find(LoadPlan, TEXT("esim_load_plan")) && Find(GetJson, TEXT("esim_get_json")) && Find(SetControls, TEXT("esim_set_controls")) && Find(StepPhysics, TEXT("esim_step_physics"))
				&& Find(RenderAudio, TEXT("esim_render_audio")) && Find(GetTelemetry, TEXT("esim_get_telemetry"))
				&& Find(GetGear, TEXT("esim_get_gear")) && Find(SetSound, TEXT("esim_set_sound")) && Find(SetRecordings, TEXT("esim_set_recordings"))
				&& Find(SetTurboSound, TEXT("esim_set_turbo_sound")) && Find(SetTyreSound, TEXT("esim_set_tyre_sound"))
				&& Find(SetScreamer, TEXT("esim_set_screamer")) && Find(SetGearSound, TEXT("esim_set_gear_sound"))
				&& Find(SetWindSound, TEXT("esim_set_wind_sound"))
				&& Find(SetTyreSlip, TEXT("esim_set_tyre_slip")) && Find(SetPlace, TEXT("esim_set_place"))
				&& Find(SetHeard, TEXT("esim_set_heard")) && Find(SetLight, TEXT("esim_set_light"))
				&& Find(PresetCount, TEXT("esim_preset_count")) && Find(PresetName, TEXT("esim_preset_name"));
		}
	};

	// Stays loaded until the game ends. Null when it is missing.
	const FNgenLibrary* Ngen()
	{
		static FNgenLibrary Library;
		static const bool bFine = Library.Load();
		return bFine ? &Library : nullptr;
	}
}

IMPLEMENT_MODULE(FDefaultModuleImpl, Ngen)

UNgenEngineComponent::UNgenEngineComponent(const FObjectInitializer& ObjectInitializer) : Super(ObjectInitializer)
{
	NumChannels = 1;
	bAutoActivate = false; // It starts by itself once the engine is loaded.
	PrimaryComponentTick.bCanEverTick = true;
}

void UNgenEngineComponent::BeginPlay()
{
	Super::BeginPlay();
	const FNgenLibrary* Library = Ngen();
	if (!Library)
	{
		UE_LOG(LogTemp, Error, TEXT("Ngen: its library is missing. Run pack.sh, see the plugin's README."));
		return;
	}
	Handle = Library->Create(float(Rate));
	if (!Handle)
		return;
	if (LiveSound == ENgenLiveSound::Always)
		SetMostLive(MostLiveCars);
	Nearby = new ngen::NearbyCar;
	Nearby->live = ngen::LiveSound(LiveSound);
	Worlds.FindOrAdd(GetWorld()).add(Nearby);
	PlayingSound = EngineSound;
	PlayingPlace = Place;
	Library->SetLight(Handle, Nearby->light());
	Library->SetPlace(Handle, esim_place_t(PlayingPlace));
	Library->SetSound(Handle, esim_sound_t(PlayingSound));
	Library->SetRecordings(Handle, Recordings);
	Library->SetTurboSound(Handle, TurboSound);
	Library->SetScreamer(Handle, Screamer);
	Library->SetTyreSound(Handle, TyreSound);
	Library->SetGearSound(Handle, GearSound);
	Library->SetWindSound(Handle, WindSound);
	LoadPicked();
	AActor* Car = GetOwner();
	Vehicle = bDrivesVehicle && Car ? Car->FindComponentByClass<UChaosWheeledVehicleMovementComponent>() : nullptr;
	if (Vehicle.IsValid())
		Vehicle->EnableMechanicalSim(false); // Its own engine and gearbox. This one is in their place.
}

bool UNgenEngineComponent::LoadPicked()
{
	if (EngineSource == ENgenEngineSource::Preset)
		return LoadPreset(Preset);
	bool bFine = false;
	if (EngineSource == ENgenEngineSource::Text)
		bFine = LoadJson(EngineText);
	else if (const FString Plan = MyEngine.ToJson(); !Built.IsEmpty() && BuiltFrom == Plan)
		bFine = LoadJson(Built);
	else
	{
		UE_LOG(LogTemp, Warning, TEXT("Ngen: this engine isn't built, so it takes a moment now. Press Build My Engine in the Details."));
		bFine = Loaded(Ngen()->LoadPlan(Handle, TCHAR_TO_UTF8(*Plan)) != 0);
	}
	if (!bFine)
		UE_LOG(LogTemp, Error, TEXT("Ngen: can't load the engine that is picked"));
	return bFine;
}

// Also in the editor, where there is no Handle.
void UNgenEngineComponent::BuildMyEngine()
{
	const FNgenLibrary* Library = Ngen();
	esim_handle* Bench = Library ? Library->Create(float(Rate)) : nullptr;
	if (!Bench)
		return;
	const FString Plan = MyEngine.ToJson();
	Modify();
	Built.Reset();
	BuiltFrom.Reset();
	if (Library->LoadPlan(Bench, TCHAR_TO_UTF8(*Plan)))
	{
		TArray<ANSICHAR> Json;
		Json.SetNumZeroed(int32(Library->GetJson(Bench, nullptr, 0)) + 1);
		Library->GetJson(Bench, Json.GetData(), uint32(Json.Num()));
		Built = UTF8_TO_TCHAR(Json.GetData());
		BuiltFrom = Plan;
		EngineSource = ENgenEngineSource::Own;
	}
	else
		UE_LOG(LogTemp, Error, TEXT("Ngen: these parts don't make an engine"));
	Library->Destroy(Bench);
}

FString FNgenPlan::ToJson() const
{
	static const TCHAR* const Shapes[] = { TEXT("inline"), TEXT("v45"), TEXT("v60"), TEXT("v72"), TEXT("v90"), TEXT("vr"), TEXT("w"), TEXT("flat"), TEXT("radial"), TEXT("rotary") };
	static const TCHAR* const PortNames[] = { TEXT("side"), TEXT("bridge"), TEXT("peripheral") };
	static const TCHAR* const Feeds[] = { TEXT("airbox"), TEXT("trumpets"), TEXT("turbo"), TEXT("roots"), TEXT("screw"), TEXT("centrifugal") };
	static const TCHAR* const Turbos[] = { TEXT("fits"), TEXT("small"), TEXT("big"), TEXT("twin"), TEXT("twin_scroll") };
	static const TCHAR* const Valves[] = { TEXT("open"), TEXT("recirculating"), TEXT("none") };
	auto Word = [](bool bOn) { return bOn ? TEXT("true") : TEXT("false"); };
	FString Json = FString::Printf(TEXT("{\"shape\":\"%s\",\"cylinders\":%d,\"rotors\":%d,\"ports\":\"%s\",\"fuel\":\"%s\",\"strokes\":%d,\"cross_plane\":%s"),
		Shapes[int32(Shape)], Cylinders, Rotors, PortNames[int32(Ports)], Fuel == ENgenFuel::Diesel ? TEXT("diesel") : TEXT("petrol"), bTwoStroke ? 2 : 4, Word(bCrossPlane));
	Json += FString::Printf(TEXT(",\"breathing\":\"%s\",\"turbo\":\"%s\",\"valve\":\"%s\",\"boost_bar\":%f,\"chambers\":%s,\"two_exhausts\":%s"),
		Feeds[int32(Breathing)], Turbos[int32(Turbo)], Valves[int32(BlowOffValve)], BoostBar, Word(bExpansionChambers), Word(bTwoExhausts));
	Json += FString::Printf(TEXT(",\"bore_mm\":%f,\"stroke_mm\":%f,\"rotor_width_mm\":%f,\"redline_rpm\":%f,\"compression\":%f,\"intake_cm\":%f"),
		BoreMm, StrokeMm, RotorWidthMm, RedlineRpm, Compression, IntakePipesCm);
	Json += FString::Printf(TEXT(",\"tuned\":%f,\"header_cm\":%f,\"header_width\":%f,\"uneven\":%f,\"tail_m\":%f,\"tail_width\":%f}"),
		ChambersMadeFor, HeadersCm, HeaderWidth, UnevenHeaders, ExhaustM, ExhaustWidth);
	return Json;
}

// What the player or the AI already gives to the car. Chaos picks forwards or reverse itself, from the same pedals.
void UNgenEngineComponent::TakePedals()
{
	const float Gas = FMath::Abs(Vehicle->GetThrottleInput()), Brake = FMath::Abs(Vehicle->GetBrakeInput());
	const bool bBackwards = Vehicle->GetTargetGear() < 0;
	Throttle = bBackwards ? FMath::Max(Gas, Brake) : Gas;
	bHandbrake = Vehicle->GetHandbrakeInput();
	if (bAutomatic)
		Gear = bBackwards ? -1 : 1;
	bStarter = bStalled && Throttle > 0.1f; // The gas starts it again.
}

// Each driven wheel gets its share. Those are the ones with Affected By Engine in their own Blueprint.
void UNgenEngineComponent::TurnWheels()
{
	int32 Driven = 0;
	for (const UChaosVehicleWheel* Wheel : Vehicle->Wheels)
		Driven += Wheel && Wheel->bAffectedByEngine;
	for (int32 i = 0; i < Vehicle->Wheels.Num(); i++)
		if (const UChaosVehicleWheel* Wheel = Vehicle->Wheels[i]; Wheel && Wheel->bAffectedByEngine)
			Vehicle->SetDriveTorque(WheelTorqueNm / Driven, i);
}

void UNgenEngineComponent::EndPlay(const EEndPlayReason::Type Reason)
{
	Stop();
	bHasEngine = bSounding = false;
	if (Nearby)
	{
		if (ngen::NearbyCars* Cars = Worlds.Find(GetWorld()))
		{
			Cars->remove(Nearby);
			if (Cars->empty())
				Worlds.Remove(GetWorld());
		}
		delete Nearby;
		Nearby = nullptr;
	}
	esim_handle* Old = nullptr;
	{
		FScopeLock Inside(&Door);
		Old = Handle;
		Handle = nullptr;
	}
	if (Old)
		Ngen()->Destroy(Old);
	Super::EndPlay(Reason);
}

bool UNgenEngineComponent::LoadPreset(const FString& Name)
{
	const bool bFine = Handle && Ngen()->LoadPreset(Handle, TCHAR_TO_UTF8(*Name));
	if (!bFine)
		UE_LOG(LogTemp, Error, TEXT("Ngen: can't load the engine %s"), *Name);
	return Loaded(bFine);
}

// Starts the sound with the first engine that loads, also when that isn't the one of BeginPlay().
bool UNgenEngineComponent::Loaded(bool bFine)
{
	if (bFine && !bHasEngine)
	{
		bHasEngine = true;
		ChooseSound(0);
	}
	return bFine;
}

// Near the player it plays live. Further away it only drives, and leaves the sound to its loops.
void UNgenEngineComponent::ChooseSound(float DeltaTime)
{
	const UWorld* World = GetWorld();
	if (!Handle || !Nearby || !World)
		return;
	Nearby->live = ngen::LiveSound(LiveSound);
	Nearby->range = LiveDistance;
	// From whoever is nearest, when several play on one screen.
	Nearby->distance = 1e9f;
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
		if (const APlayerController* Player = It->Get(); Player && Player->IsLocalController())
		{
			FVector Ear, Front, Right;
			Player->GetAudioListenerPosition(Ear, Front, Right);
			Nearby->distance = FMath::Min(Nearby->distance, float(FVector::Dist(Ear, GetComponentLocation())));
		}
	ngen::NearbyCars& Cars = Worlds.FindOrAdd(World);
	Cars.most = MostLive;
	Cars.choose(GFrameCounter);
	Nearby->fade(DeltaTime);
	Ngen()->SetLight(Handle, Nearby->light());
	Ngen()->SetHeard(Handle, Nearby->live_loudness());
	const bool bWanted = bHasEngine && Nearby->plays();
	if (bWanted == bSounding)
		return;
	bSounding = bWanted;
	if (bWanted)
		Start();
	else
		Stop();
}

void UNgenEngineComponent::SetMostLive(int32 Cars)
{
	MostLive = FMath::Max(Cars, 0);
}

float UNgenEngineComponent::GetLiveLoudness() const
{
	return Nearby ? Nearby->live_loudness() : 0;
}

float UNgenEngineComponent::GetLoopsLoudness() const
{
	return Nearby ? Nearby->loops_loudness() : 1;
}

TArray<FString> UNgenEngineComponent::GetPresetNames()
{
	TArray<FString> Names;
	if (const FNgenLibrary* Library = Ngen())
		for (uint32 i = 0; i < Library->PresetCount(); i++)
			Names.Add(UTF8_TO_TCHAR(Library->PresetName(i)));
	return Names;
}

bool UNgenEngineComponent::LoadJson(const FString& Json)
{
	return Loaded(Handle && Ngen()->LoadJson(Handle, TCHAR_TO_UTF8(*Json)));
}

void UNgenEngineComponent::TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* ThisTickFunction)
{
	Super::TickComponent(DeltaTime, TickType, ThisTickFunction);
	if (!Handle)
		return;
	if (PlayingSound != EngineSound)
	{
		PlayingSound = EngineSound;
		Ngen()->SetSound(Handle, esim_sound_t(PlayingSound));
	}
	if (PlayingPlace != Place)
	{
		PlayingPlace = Place;
		Ngen()->SetPlace(Handle, esim_place_t(PlayingPlace));
	}
	Ngen()->SetRecordings(Handle, Recordings);
	Ngen()->SetTurboSound(Handle, TurboSound);
	Ngen()->SetScreamer(Handle, Screamer);
	Ngen()->SetTyreSound(Handle, TyreSound);
	Ngen()->SetGearSound(Handle, GearSound);
	Ngen()->SetWindSound(Handle, WindSound);
	Ngen()->SetTyreSlip(Handle, TyreSlip);
	if (Vehicle.IsValid())
		TakePedals();
	const AActor* Car = GetOwner();
	if (bSpeedFromOwner && Car)
		ForwardSpeedCmPerS = float(FVector::DotProduct(Car->GetVelocity(), Car->GetActorForwardVector()));
	esim_controls_t Controls = {};
	Controls.throttle = Throttle;
	Controls.brake = DynoBrake;
	Controls.clutch_pedal = ClutchPedal;
	Controls.seat_blend = InCabin;
	Controls.car_speed_mps = ForwardSpeedCmPerS / 100;
	Controls.gear = Gear;
	Controls.automatic = bAutomatic;
	Controls.ignition_on = bIgnition;
	Controls.starter = bStarter;
	Controls.antilag = bAntilag;
	Controls.handbrake = bHandbrake;
	Controls.condition = Condition;
	Ngen()->SetControls(Handle, &Controls);
	Ngen()->StepPhysics(Handle, DeltaTime);

	esim_telemetry_t Now = {};
	Ngen()->GetTelemetry(Handle, &Now);
	WheelTorqueNm = Now.wheel_torque_nm;
	Rpm = Now.rpm;
	CurrentGear = Ngen()->GetGear(Handle);
	BoostBar = Now.boost_bar;
	CoolantC = Now.coolant_c;
	bStalled = Now.stalled != 0;
	ExhaustFlash = Now.pop_flash;
	if (Vehicle.IsValid())
		TurnWheels();
	ChooseSound(DeltaTime);
}

bool UNgenEngineComponent::Init(int32& SampleRate)
{
	SampleRate = Rate; // Unreal turns it into what the speakers want.
	return true;
}

// On the audio thread.
int32 UNgenEngineComponent::OnGenerateAudio(float* OutAudio, int32 NumSamples)
{
	FScopeLock Inside(&Door);
	if (Handle)
		Ngen()->RenderAudio(Handle, OutAudio, NumSamples);
	else
		FMemory::Memzero(OutAudio, NumSamples * sizeof(float));
	return NumSamples;
}
