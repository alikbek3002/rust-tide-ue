#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RTAudio.generated.h"

class UAudioComponent;
class USoundWave;
class USoundAttenuation;

/** Разовые звуки. Порядок совпадает с файлами в /Game/RustTide/Sound (см. RTAudio.cpp). */
enum class ERTSound : uint8 { Shot, Explosion, Splash, Click, Beacon, Count };

/**
 * Звук игры. Один актёр на уровень, его ставит ARTGameMode.
 * Две петли: фон (ветер и вода) играет всегда, мотор едет вместе с машиной игрока —
 * высота тона и громкость зависят от скорости и газа. Разовые звуки — Play / PlayUI.
 * Если звуковых файлов нет (контент не пересобран), всё молча пропускается.
 */
UCLASS()
class RUSTTIDE_API ARTAudio : public AActor
{
	GENERATED_BODY()

public:
	ARTAudio();
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;

	static ARTAudio* Get(const UObject* WorldContext);

	/** Звук в точке мира (см): тише с расстоянием до камеры игрока, слева/справа по стерео. */
	void Play(ERTSound Sound, const FVector& At, float Volume = 1.f);
	/** Звук интерфейса: без места и расстояния. */
	void PlayUI(ERTSound Sound, float Volume = 1.f, float Pitch = 1.f);

private:
	UPROPERTY() TArray<TObjectPtr<USoundWave>> Sounds; // по ERTSound
	UPROPERTY() TObjectPtr<USoundWave> EngineWave;
	UPROPERTY() TObjectPtr<USoundWave> AmbienceWave;
	UPROPERTY() TObjectPtr<USoundAttenuation> Falloff;
	UPROPERTY(VisibleAnywhere) TObjectPtr<UAudioComponent> AmbienceLoop;
	UPROPERTY(VisibleAnywhere) TObjectPtr<UAudioComponent> EngineLoop;

	bool bMatchBound = false;
	double EngineLoad = 0;   // сглаженная нагрузка мотора 0…1
	double EngineVolume = 0; // сглаженная громкость

	void LoadSounds();
	void UpdateEngine(float Dt);
	void OnMatchEvent(const FText& Message, bool bGood);
};
