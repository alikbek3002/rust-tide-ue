#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RTWorld.h"
#include "RTIsland.generated.h"

class UProceduralMeshComponent;
class UStaticMesh;
class UMaterialInterface;

/** Точка, вокруг которой не ставим дома и мусор (старт танка, мишени). */
struct FRTClearing
{
	double X, Z, R;
};

/**
 * Остров «Старый порт»: рельеф, вода, дома, контейнеры, брошенные машины, мусор, небо и свет.
 * Всё строится в BeginPlay из тех же формул, что и в браузерной версии, поэтому карта всегда одинаковая.
 */
UCLASS()
class RUSTTIDE_API ARTIsland : public AActor
{
	GENERATED_BODY()

public:
	ARTIsland();

	/** Препятствия для езды и снарядов, в метрах. */
	TArray<RT::FCollider> Colliders;

	void Build(const TArray<FRTClearing>& Clear);

	static ARTIsland* Get(const UObject* WorldContext);

private:
	UPROPERTY(VisibleAnywhere) TObjectPtr<UProceduralMeshComponent> Terrain;
	UPROPERTY(VisibleAnywhere) TObjectPtr<UProceduralMeshComponent> Water;

	void BuildTerrain();
	void BuildWater();
	void BuildSky();
	void BuildCity(const TArray<FRTClearing>& Clear);
	void BuildProps(const TArray<FRTClearing>& Clear);

	/** Ставит статическую модель. Scale — множитель, Yaw в градусах. */
	UStaticMeshComponent* Place(UStaticMesh* Mesh, const FVector& Location, float Yaw, const FVector& Scale, UMaterialInterface* Material = nullptr);

	/** Первая статическая модель из папки /Game/RustTide/Props/<Name>. */
	static UStaticMesh* PropMesh(const FString& Name);
};
