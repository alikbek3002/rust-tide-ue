#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RTEffects.generated.h"

class UInstancedStaticMeshComponent;
class UPointLightComponent;

/** Частица: позиция и скорость в см, цвет с переходом к концу жизни. */
struct FRTParticle
{
	FVector P = FVector::ZeroVector;
	FVector V = FVector::ZeroVector;
	double Life = 0, MaxLife = 1;
	double Size = 1;     // м
	double Grow = 0;     // во сколько раз вырастет к концу
	double Gravity = 0;  // м/с²
	double Drag = 0;
	double Alpha = 1;
	FLinearColor From = FLinearColor::White;
	FLinearColor To = FLinearColor::White;
	FRotator Spin = FRotator::ZeroRotator, Rot = FRotator::ZeroRotator;
	bool bBounce = false;
};

/**
 * Дым, огонь, брызги, обломки и вспышки света на трёх пулах InstancedStaticMesh.
 * Прозрачность и цвет каждой частицы уходят в материал через Per-Instance Custom Data (0 — сила, 1–3 — цвет).
 */
UCLASS()
class RUSTTIDE_API ARTEffects : public AActor
{
	GENERATED_BODY()

public:
	ARTEffects();
	virtual void Tick(float DeltaSeconds) override;

	static ARTEffects* Get(const UObject* WorldContext);

	void Explosion(const FVector& At, bool bBig);
	void Splash(const FVector& At);
	void Muzzle(const FVector& At, const FVector& Dir, double GroundZ);
	void Tracer(const FVector& At);
	void Exhaust(const FVector& At, double Power);
	void Dust(const FVector& At, double Power);
	void Wake(const FVector& At);
	void Burn(const FVector& At);

private:
	struct FPool
	{
		UInstancedStaticMeshComponent* Mesh = nullptr;
		TArray<FRTParticle> Items;
		TArray<FTransform> Xf;
		TArray<float> Custom;
		int32 Cursor = 0;
		bool bBillboard = false; // плоские клубы всегда повёрнуты к камере
	};

	UPROPERTY(VisibleAnywhere) TObjectPtr<UInstancedStaticMeshComponent> SmokeMesh;
	UPROPERTY(VisibleAnywhere) TObjectPtr<UInstancedStaticMeshComponent> FireMesh;
	UPROPERTY(VisibleAnywhere) TObjectPtr<UInstancedStaticMeshComponent> DebrisMesh;
	UPROPERTY() TArray<TObjectPtr<UPointLightComponent>> Lights;
	TArray<double> LightT, LightPeak;
	int32 LightCursor = 0;

	FPool Smoke, Fire, Debris;

	void InitPool(FPool& Pool, UInstancedStaticMeshComponent* Mesh, int32 Count);
	FRTParticle& Spawn(FPool& Pool);
	void UpdatePool(FPool& Pool, float Dt);
	void Flash(const FVector& At, double Peak);
};
