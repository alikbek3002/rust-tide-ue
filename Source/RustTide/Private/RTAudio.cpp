#include "RTAudio.h"
#include "RTKrab.h"
#include "RTMatch.h"
#include "RTWorld.h"
#include "Components/AudioComponent.h"
#include "Sound/SoundWave.h"
#include "Sound/SoundAttenuation.h"
#include "Kismet/GameplayStatics.h"
#include "EngineUtils.h"

namespace
{
	/** Имена файлов в /Game/RustTide/Sound, по порядку ERTSound. */
	const TCHAR* const RTSoundFiles[(int32)ERTSound::Count] = { TEXT("shot"), TEXT("explosion"), TEXT("splash"), TEXT("ui_click"), TEXT("beacon") };

	USoundWave* LoadRTWave(const TCHAR* Name)
	{
		// Нет файла — вернёт nullptr и напишет предупреждение в лог; игра продолжится без звука
		return LoadObject<USoundWave>(nullptr, *FString::Printf(TEXT("/Game/RustTide/Sound/%s.%s"), Name, Name));
	}

	double SmoothTo(double Cur, double Target, double Lambda, double Dt)
	{
		return FMath::Lerp(Cur, Target, 1.0 - FMath::Exp(-Lambda * Dt));
	}
}

ARTAudio::ARTAudio()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostPhysics;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));

	AmbienceLoop = CreateDefaultSubobject<UAudioComponent>(TEXT("Ambience"));
	AmbienceLoop->SetupAttachment(RootComponent);
	AmbienceLoop->bAutoActivate = false;
	AmbienceLoop->bAllowSpatialization = false; // фон звучит одинаково отовсюду
	AmbienceLoop->bIsUISound = false;

	EngineLoop = CreateDefaultSubobject<UAudioComponent>(TEXT("Engine"));
	EngineLoop->SetupAttachment(RootComponent);
	EngineLoop->bAutoActivate = false;
	EngineLoop->bAllowSpatialization = false; // свой мотор слышен ровно, камера всё время рядом
}

ARTAudio* ARTAudio::Get(const UObject* WorldContext)
{
	UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	if (!World) return nullptr;
	TActorIterator<ARTAudio> It(World);
	return It ? *It : nullptr;
}

void ARTAudio::LoadSounds()
{
	Sounds.Reset();
	for (int32 I = 0; I < (int32)ERTSound::Count; ++I) Sounds.Add(LoadRTWave(RTSoundFiles[I]));
	EngineWave = LoadRTWave(TEXT("engine_loop"));
	AmbienceWave = LoadRTWave(TEXT("ambience_loop"));

	// Затухание с расстоянием: до 25 м полная громкость, к 25 + 260 м — тишина. Ассета нет, собираем в коде
	Falloff = NewObject<USoundAttenuation>(this);
	Falloff->Attenuation.bAttenuate = true;
	Falloff->Attenuation.bSpatialize = true;
	Falloff->Attenuation.DistanceAlgorithm = EAttenuationDistanceModel::Linear;
	Falloff->Attenuation.AttenuationShapeExtents = FVector(25 * RT::M, 0, 0);
	Falloff->Attenuation.FalloffDistance = 260 * RT::M;
}

void ARTAudio::BeginPlay()
{
	Super::BeginPlay();
	LoadSounds();
	if (AmbienceWave)
	{
		// Петля зациклена в самом файле (looping = True в build_content.py)
		AmbienceLoop->SetSound(AmbienceWave);
		AmbienceLoop->SetVolumeMultiplier(0.8f);
		AmbienceLoop->Play();
	}
	if (EngineWave)
	{
		EngineLoop->SetSound(EngineWave);
		EngineLoop->SetVolumeMultiplier(0.001f);
		EngineLoop->Play();
	}
}

void ARTAudio::Play(ERTSound Sound, const FVector& At, float Volume)
{
	const int32 I = (int32)Sound;
	USoundWave* Wave = Sounds.IsValidIndex(I) ? Sounds[I].Get() : nullptr;
	if (!Wave) return;
	// Чуть разная высота, чтобы десять выстрелов подряд не звучали одинаково
	const float Pitch = FMath::FRandRange(0.92f, 1.08f);
	UGameplayStatics::PlaySoundAtLocation(this, Wave, At, Volume, Pitch, 0.f, Falloff.Get());
}

void ARTAudio::PlayUI(ERTSound Sound, float Volume, float Pitch)
{
	const int32 I = (int32)Sound;
	USoundWave* Wave = Sounds.IsValidIndex(I) ? Sounds[I].Get() : nullptr;
	if (!Wave) return;
	UGameplayStatics::PlaySound2D(this, Wave, Volume, Pitch);
}

void ARTAudio::OnMatchEvent(const FText& /*Message*/, bool bGood)
{
	// Сигнал маяка на каждое событие боя: в нашу пользу — звонче, против — ниже и тише
	PlayUI(ERTSound::Beacon, bGood ? 0.8f : 0.55f, bGood ? 1.f : 0.75f);
}

void ARTAudio::UpdateEngine(float Dt)
{
	if (!EngineWave) return;
	const ARTKrab* Player = Cast<ARTKrab>(UGameplayStatics::GetPlayerPawn(this, 0));
	double WantLoad = 0, WantVolume = 0;
	if (Player)
	{
		EngineLoop->SetWorldLocation(Player->GetActorLocation()); // мотор едет с машиной
		// Мотор слышен в бою, пока машина цела. Заглох в воде — тишина: это тоже подсказка игроку
		const bool bRunning = Player->bStarted && Player->bAlive && Player->State != ERTTankState::Stalled;
		if (bRunning)
		{
			const double SpeedK = FMath::Clamp(FMath::Abs(Player->Speed) / FMath::Max(1.0, Player->Spec().MaxSpeed), 0.0, 1.0);
			const double Throttle = FMath::Clamp(FMath::Abs(Player->Control.Throttle), 0.0, 1.0);
			WantLoad = FMath::Clamp(SpeedK * 0.7 + Throttle * 0.3, 0.0, 1.0);
			WantVolume = 0.35 + 0.45 * WantLoad;
		}
	}
	EngineLoad = SmoothTo(EngineLoad, WantLoad, 3.0, Dt);
	EngineVolume = SmoothTo(EngineVolume, WantVolume, 4.0, Dt);
	EngineLoop->SetPitchMultiplier(FMath::Lerp(0.8f, 1.6f, (float)EngineLoad));
	EngineLoop->SetVolumeMultiplier(FMath::Max(0.001f, (float)EngineVolume));
}

void ARTAudio::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!bMatchBound)
	{
		if (ARTMatch* Match = ARTMatch::Get(this))
		{
			Match->OnEvent.AddUObject(this, &ARTAudio::OnMatchEvent);
			bMatchBound = true;
		}
	}
	UpdateEngine(FMath::Min(DeltaSeconds, 0.1f));
}
