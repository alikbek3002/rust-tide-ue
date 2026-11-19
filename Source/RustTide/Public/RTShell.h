#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RTShell.generated.h"

class ARTKrab;
class ARTTarget;
class UPointLightComponent;

/** Снаряд-трассер: летит по баллистике (м/с), взрывается о машину, мишень, дом, землю или воду. Урон — из паспорта стрелявшего. */
UCLASS()
class RUSTTIDE_API ARTShell : public AActor
{
	GENERATED_BODY()

public:
	ARTShell();

	static ARTShell* Launch(UWorld* World, const FVector& Pos, const FVector& VelocityMps, ARTKrab* Owner);
	virtual void Tick(float DeltaSeconds) override;

private:
	UPROPERTY(VisibleAnywhere) TObjectPtr<UStaticMeshComponent> Tracer;
	UPROPERTY(VisibleAnywhere) TObjectPtr<UPointLightComponent> Glow;
	UPROPERTY() TObjectPtr<ARTKrab> Shooter;
	FVector Vel = FVector::ZeroVector; // м/с, оси Unreal
	double Age = 0;
	double Damage = 40;                // прямое попадание по машине

	bool Collide();
	void Impact(const FVector& At, bool bWater, ARTTarget* Direct, ARTKrab* DirectVehicle);
};
