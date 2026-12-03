#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RTTide.generated.h"

class UMaterialParameterCollection;

USTRUCT(BlueprintType)
struct FRTTidePhase
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere) FText Name;
	UPROPERTY(EditAnywhere) FText Hint;
	UPROPERTY(EditAnywhere) FText Until; // «до прилива» — подпись для предыдущей фазы
	UPROPERTY(EditAnywhere) float Duration = 90.f;
	UPROPERTY(EditAnywhere) float Level = 0.f; // м, улицы стоят на 0,5 м
};

DECLARE_MULTICAST_DELEGATE_TwoParams(FRTOnPhaseChanged, const FRTTidePhase&, int32);

/**
 * Цикл прилива: отлив → прилив → шторм. Главная механика игры.
 * Каждый кадр отдаёт уровень воды в коллекцию параметров материалов MPC_RT_Tide (вода, мокрая земля).
 */
UCLASS()
class RUSTTIDE_API ARTTide : public AActor
{
	GENERATED_BODY()

public:
	ARTTide();

	UPROPERTY(EditAnywhere, Category = "Tide") TArray<FRTTidePhase> Phases;
	UPROPERTY(EditAnywhere, Category = "Tide") float Transition = 14.f;
	UPROPERTY(EditAnywhere, Replicated, Category = "Tide") bool bRunning = false;

	/** Часы сервера для подключившихся телефонов: у всех вода должна стоять одинаково. */
	UPROPERTY(ReplicatedUsing = OnRep_Clock) float NetT = 0;
	UPROPERTY(ReplicatedUsing = OnRep_Clock) float NetTime = 0;
	UFUNCTION() void OnRep_Clock();
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	/** Время для волн, общее у кода и материала воды. */
	double Time = 0;
	/** Секунды от начала цикла. */
	double T = 0;
	/** До этой высоты земля ещё мокрая после отлива, м. */
	double WetLine = 0;

	FRTOnPhaseChanged OnPhaseChanged;

	virtual void Tick(float DeltaSeconds) override;

	int32 PhaseIndex() const;
	const FRTTidePhase& Phase() const { return Phases[PhaseIndex()]; }
	const FRTTidePhase& NextPhase() const { return Phases[(PhaseIndex() + 1) % Phases.Num()]; }
	double PhaseStart(int32 Index) const;
	double Total() const;
	double PhaseTime() const { return T - PhaseStart(PhaseIndex()); }
	double TimeLeft() const { return Phase().Duration - PhaseTime(); }

	/** Уровень воды, м. */
	double Level() const;
	/** 0 в спокойную воду, 1 в разгар шторма. */
	double Storm() const;
	double WaveAmp() const { return 1.0 + Storm() * 1.4; }

	/** Высота воды с волной в точке, м. */
	double WaterY(double X, double Z) const;

	void Skip();

	static ARTTide* Get(const UObject* WorldContext);

private:
	UPROPERTY() TObjectPtr<UMaterialParameterCollection> Collection;
	int32 LastPhase = 0;
};
