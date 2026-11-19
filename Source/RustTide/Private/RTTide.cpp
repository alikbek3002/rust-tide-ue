#include "RTTide.h"
#include "RTWorld.h"
#include "EngineUtils.h"
#include "Kismet/KismetMaterialLibrary.h"
#include "Materials/MaterialParameterCollection.h"

#define LOCTEXT_NAMESPACE "RustTide"

ARTTide::ARTTide()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PrePhysics;

	Phases = {
		{ LOCTEXT("Low", "Отлив"), LOCTEXT("LowHint", "Суша открыта. Танки хозяйничают на улицах."), LOCTEXT("LowUntil", "до отлива"), 90.f, 0.f },
		{ LOCTEXT("High", "Прилив"), LOCTEXT("HighHint", "Улицы уходят под воду. «Краб» встаёт на понтоны."), LOCTEXT("HighUntil", "до прилива"), 120.f, 2.4f },
		{ LOCTEXT("Storm", "Шторм"), LOCTEXT("StormHint", "Над водой остались только холмы и крыши."), LOCTEXT("StormUntil", "до шторма"), 90.f, 4.6f },
	};
	T = Transition;

	static ConstructorHelpers::FObjectFinder<UMaterialParameterCollection> MPC(TEXT("/Game/RustTide/Materials/MPC_RT_Tide.MPC_RT_Tide"));
	Collection = MPC.Object;
}

ARTTide* ARTTide::Get(const UObject* WorldContext)
{
	UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	if (!World)
	{
		return nullptr;
	}
	TActorIterator<ARTTide> It(World);
	return It ? *It : nullptr;
}

double ARTTide::Total() const
{
	double Sum = 0;
	for (const FRTTidePhase& P : Phases) Sum += P.Duration;
	return Sum;
}

double ARTTide::PhaseStart(int32 Index) const
{
	double Acc = 0;
	for (int32 K = 0; K < Index; ++K) Acc += Phases[K].Duration;
	return Acc;
}

int32 ARTTide::PhaseIndex() const
{
	double Acc = 0;
	for (int32 I = 0; I < Phases.Num(); ++I)
	{
		Acc += Phases[I].Duration;
		if (T < Acc) return I;
	}
	return Phases.Num() - 1;
}

double ARTTide::Level() const
{
	const int32 I = PhaseIndex();
	const double Prev = Phases[(I + Phases.Num() - 1) % Phases.Num()].Level;
	return FMath::Lerp(Prev, (double)Phases[I].Level, RT::SmoothStep(0, Transition, PhaseTime()));
}

double ARTTide::Storm() const
{
	return RT::SmoothStep(2.4, 4.6, Level());
}

double ARTTide::WaterY(double X, double Z) const
{
	return Level() + RT::Wave(X, Z, Time, WaveAmp());
}

void ARTTide::Skip()
{
	const int32 Next = (PhaseIndex() + 1) % Phases.Num();
	T = PhaseStart(Next) + 0.001;
}

void ARTTide::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	Time += DeltaSeconds;
	if (bRunning)
	{
		T = FMath::Fmod(T + DeltaSeconds, Total());
	}
	const int32 I = PhaseIndex();
	if (I != LastPhase)
	{
		LastPhase = I;
		OnPhaseChanged.Broadcast(Phases[I], I);
	}
	const double L = Level();
	WetLine = FMath::Max(L, WetLine - DeltaSeconds * 0.03);

	if (Collection)
	{
		UKismetMaterialLibrary::SetScalarParameterValue(this, Collection, TEXT("WaterLevel"), L * RT::M);
		UKismetMaterialLibrary::SetScalarParameterValue(this, Collection, TEXT("WetLine"), WetLine * RT::M);
		UKismetMaterialLibrary::SetScalarParameterValue(this, Collection, TEXT("Storm"), Storm());
		UKismetMaterialLibrary::SetScalarParameterValue(this, Collection, TEXT("WaveAmp"), WaveAmp());
		UKismetMaterialLibrary::SetScalarParameterValue(this, Collection, TEXT("WaveTime"), FMath::Fmod(Time, 10000.0));
	}
}

#undef LOCTEXT_NAMESPACE
