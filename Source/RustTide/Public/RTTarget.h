#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RTTarget.generated.h"

UENUM()
enum class ERTTargetKind : uint8 { Wreck, Barge };

/**
 * Мишень: обломок танка на суше или баржа, которая дрейфует по каналу и поднимается с приливом.
 * После уничтожения горит и через 6 секунд появляется снова.
 */
UCLASS()
class RUSTTIDE_API ARTTarget : public AActor
{
	GENERATED_BODY()

public:
	ARTTarget();

	void Setup(ERTTargetKind InKind, double HomeX, double HomeZ);
	virtual void Tick(float DeltaSeconds) override;

	ERTTargetKind Kind = ERTTargetKind::Wreck;
	double Radius = 3;    // м
	double Hp = 100;
	static constexpr double MaxHp = 100;
	bool bAlive = true;

	/** Точка прицеливания (центр корпуса), Unreal. */
	FVector Center() const;

	/** Взрыв в точке At: прямое попадание в Direct или осколки по всем рядом. true — кого-то задело. */
	static bool ApplyExplosion(UWorld* World, const FVector& At, ARTTarget* Direct, int32& OutDestroyed);
	static ARTTarget* HitTest(UWorld* World, const FVector& P);

	static int32 DestroyedTotal;

private:
	double HomeX = 0, HomeZ = 0;
	double RespawnT = 0;
	double SpawnAnim = 1;
	double HitPulse = 0;
	double BurnTimer = 0;

	UStaticMeshComponent* Part(UStaticMesh* Mesh, const FVector& Loc, const FVector& Scale, const FRotator& Rot, UMaterialInterface* Mat);
	void Damage(double Amount);
};
