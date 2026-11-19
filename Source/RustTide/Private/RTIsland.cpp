#include "RTIsland.h"
#include "ProceduralMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "AssetRegistry/AssetRegistryModule.h"
#include "EngineUtils.h"
#include "Engine/DirectionalLight.h"
#include "Components/DirectionalLightComponent.h"
#include "Engine/SkyLight.h"
#include "Components/SkyLightComponent.h"
#include "Components/SkyAtmosphereComponent.h"
#include "Components/VolumetricCloudComponent.h"
#include "Engine/ExponentialHeightFog.h"
#include "Components/ExponentialHeightFogComponent.h"
#include "Engine/TextureCube.h"

namespace
{
	constexpr TCHAR MatDir[] = TEXT("/Game/RustTide/Materials/");

	UMaterialInterface* Mat(const TCHAR* Name)
	{
		const FString Path = FString::Printf(TEXT("%s%s.%s"), MatDir, Name, Name);
		return LoadObject<UMaterialInterface>(nullptr, *Path);
	}

	UStaticMesh* EngineCube()
	{
		return LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cube.Cube"));
	}

	bool Near(double X, double Z, const TArray<FRTClearing>& Clear)
	{
		for (const FRTClearing& C : Clear)
		{
			if (FMath::Square(X - C.X) + FMath::Square(Z - C.Z) < C.R * C.R) return true;
		}
		return false;
	}
}

ARTIsland::ARTIsland()
{
	PrimaryActorTick.bCanEverTick = false;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	// Дома и детали ставятся статичными, к подвижному корню их не прикрепить
	RootComponent->SetMobility(EComponentMobility::Static);
	Terrain = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Terrain"));
	Terrain->SetupAttachment(RootComponent);
	Water = CreateDefaultSubobject<UProceduralMeshComponent>(TEXT("Water"));
	Water->SetupAttachment(RootComponent);
	Water->SetCastShadow(false);
	Water->SetCollisionEnabled(ECollisionEnabled::NoCollision);
}

ARTIsland* ARTIsland::Get(const UObject* WorldContext)
{
	UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	if (!World) return nullptr;
	TActorIterator<ARTIsland> It(World);
	return It ? *It : nullptr;
}

void ARTIsland::Build(const TArray<FRTClearing>& Clear)
{
	BuildSky();
	BuildTerrain();
	BuildWater();
	BuildCity(Clear);
	BuildProps(Clear);
}

// ---------------------------------------------------------------- рельеф

void ARTIsland::BuildTerrain()
{
	// Сетка 1 м. Цвет вершины = веса четырёх фотоматериалов: R грязь, G асфальт, B бетон, A трава.
	const int32 N = 240;
	const double Step = RT::MapHalf * 2 / N;
	TArray<FVector> V;
	TArray<FVector> Nrm;
	TArray<FVector2D> UV;
	TArray<FLinearColor> Col;
	TArray<FProcMeshTangent> Tan;
	TArray<int32> Tri;
	V.Reserve((N + 1) * (N + 1));
	for (int32 Row = 0; Row <= N; ++Row)
	{
		const double Z = -RT::MapHalf + Row * Step;
		for (int32 C = 0; C <= N; ++C)
		{
			const double X = -RT::MapHalf + C * Step;
			const double H = RT::GroundHeight(X, Z);
			V.Add(RT::ToUE(X, H, Z));
			const double E = 0.5;
			const double Dx = (RT::GroundHeight(X + E, Z) - RT::GroundHeight(X - E, Z)) / (2 * E);
			const double Dz = (RT::GroundHeight(X, Z + E) - RT::GroundHeight(X, Z - E)) / (2 * E);
			Nrm.Add(FVector(-Dx, -Dz, 1).GetSafeNormal());
			Tan.Add(FProcMeshTangent(FVector(1, 0, Dx).GetSafeNormal(), false));
			UV.Add(FVector2D(X, Z));

			const double Town = RT::SmoothStep(0.2, 0.45, H) * (1 - RT::SmoothStep(0.9, 1.6, H));
			const double Road = RT::Roadness(X, Z);
			const double Dirt = RT::SmoothStep(0.62, 0.85, RT::Blotch(X, Z)) * 0.8;
			const double Mud = 1 - RT::SmoothStep(0.2, 0.45, H) + Town * (1 - Road) * Dirt;
			FLinearColor W(Mud, Town * Road, Town * (1 - Road) * (1 - Dirt), RT::SmoothStep(0.9, 1.6, H));
			const float Sum = FMath::Max(W.R + W.G + W.B + W.A, 1e-3f);
			Col.Add(FLinearColor(W.R / Sum, W.G / Sum, W.B / Sum, W.A / Sum));
		}
	}
	for (int32 Row = 0; Row < N; ++Row)
	{
		for (int32 C = 0; C < N; ++C)
		{
			const int32 I = Row * (N + 1) + C;
			Tri.Append({ I, I + N + 1, I + 1, I + 1, I + N + 1, I + N + 2 });
		}
	}
	Terrain->CreateMeshSection_LinearColor(0, V, Tri, Nrm, UV, Col, Tan, false);
	Terrain->SetMaterial(0, Mat(TEXT("M_RT_Terrain")));
}

// ---------------------------------------------------------------- вода

void ARTIsland::BuildWater()
{
	// Плоская сетка 2 м на высоте 0. Уровень прилива и волны добавляет материал (World Position Offset).
	const int32 N = 220;
	const double Half = 220.0;
	const double Step = Half * 2 / N;
	TArray<FVector> V;
	TArray<FVector> Nrm;
	TArray<FVector2D> UV;
	TArray<FLinearColor> Col;
	TArray<FProcMeshTangent> Tan;
	TArray<int32> Tri;
	for (int32 Row = 0; Row <= N; ++Row)
	{
		for (int32 C = 0; C <= N; ++C)
		{
			const double X = -Half + C * Step;
			const double Z = -Half + Row * Step;
			V.Add(RT::ToUE(X, 0, Z));
			Nrm.Add(FVector::UpVector);
			Tan.Add(FProcMeshTangent(FVector::ForwardVector, false));
			UV.Add(FVector2D(X, Z));
			// В альфе — глубина в метрах при нулевом уровне воды, для пены и прозрачности
			Col.Add(FLinearColor(0, 0, 0, FMath::Clamp(-RT::GroundHeight(X, Z) / 12.0 + 0.5, 0.0, 1.0)));
		}
	}
	for (int32 Row = 0; Row < N; ++Row)
	{
		for (int32 C = 0; C < N; ++C)
		{
			const int32 I = Row * (N + 1) + C;
			Tri.Append({ I, I + N + 1, I + 1, I + 1, I + N + 1, I + N + 2 });
		}
	}
	// Море до горизонта: от каждого края сетки веер больших треугольников к далёким углам
	{
		const double Far = 2500.0;
		const int32 Corner[4] = { V.Num(), V.Num() + 1, V.Num() + 2, V.Num() + 3 }; // (−,−) (+,−) (+,+) (−,+)
		const double Cx[4] = { -Far, Far, Far, -Far };
		const double Cz[4] = { -Far, -Far, Far, Far };
		for (int32 K = 0; K < 4; ++K)
		{
			V.Add(RT::ToUE(Cx[K], 0, Cz[K]));
			Nrm.Add(FVector::UpVector);
			Tan.Add(FProcMeshTangent(FVector::ForwardVector, false));
			UV.Add(FVector2D(Cx[K], Cz[K]));
			Col.Add(FLinearColor(0, 0, 0, 1));
		}
		auto Edge = [N](int32 Side, int32 I) -> int32
		{
			switch (Side)
			{
			case 0: return I;                       // z = −Half, x растёт
			case 1: return I * (N + 1) + N;         // x = +Half, z растёт
			case 2: return N * (N + 1) + (N - I);   // z = +Half, x убывает
			default: return (N - I) * (N + 1);      // x = −Half, z убывает
			}
		};
		for (int32 Side = 0; Side < 4; ++Side)
		{
			const int32 Fa = Corner[Side];
			const int32 Fb = Corner[(Side + 1) % 4];
			for (int32 I = 0; I < N; ++I)
			{
				Tri.Append({ Edge(Side, I), Edge(Side, I + 1), I < N / 2 ? Fa : Fb });
			}
			Tri.Append({ Edge(Side, N / 2), Fb, Fa });
		}
	}
	Water->CreateMeshSection_LinearColor(0, V, Tri, Nrm, UV, Col, Tan, false);
	Water->SetMaterial(0, Mat(TEXT("M_RT_Water")));
	// Волны поднимают воду до +4,6 м прилива и ±0,8 м шторма: расширяем границы, чтобы не отсекалась
	Water->SetBoundsScale(1.5f);
}

// ---------------------------------------------------------------- небо

void ARTIsland::BuildSky()
{
	UWorld* World = GetWorld();
	FActorSpawnParameters P;
	P.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	// Закатное солнце низко над морем: на панораме неба оно стоит по азимуту −135°, свет идёт навстречу
	ADirectionalLight* Sun = World->SpawnActor<ADirectionalLight>(FVector::ZeroVector, FRotator(-18.f, 45.f, 0.f), P);
	if (UDirectionalLightComponent* L = Cast<UDirectionalLightComponent>(Sun->GetLightComponent()))
	{
		L->SetMobility(EComponentMobility::Movable);
		L->SetIntensity(10.f);
		L->SetLightColor(FLinearColor(1.f, 0.74f, 0.5f));
		L->SetDynamicShadowDistanceMovableLight(22000.f);
		L->SetDynamicShadowCascades(3);
		L->LightSourceAngle = 1.5f;
	}

	// Небо — фотопанорама на огромной сфере (так оно одинаково на телефоне и на ПК)
	if (UStaticMesh* Sphere = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Sphere.Sphere")))
	{
		UStaticMeshComponent* SkyDome = NewObject<UStaticMeshComponent>(this);
		SkyDome->SetStaticMesh(Sphere);
		SkyDome->SetMobility(EComponentMobility::Static);
		SkyDome->SetupAttachment(RootComponent);
		SkyDome->SetWorldScale3D(FVector(4000.f));
		SkyDome->SetCastShadow(false);
		SkyDome->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		SkyDome->SetMaterial(0, Mat(TEXT("M_RT_Sky")));
		SkyDome->RegisterComponent();
	}

	// Свет от неба: холодный голубой в тенях, он же даёт отражения на воде и броне
	ASkyLight* Sky = World->SpawnActor<ASkyLight>(FVector::ZeroVector, FRotator::ZeroRotator, P);
	if (USkyLightComponent* S = Sky->GetLightComponent())
	{
		S->SetMobility(EComponentMobility::Movable);
		if (UTextureCube* Cube = LoadObject<UTextureCube>(nullptr, TEXT("/Game/RustTide/Sky/sky_light.sky_light")))
		{
			S->SourceType = SLS_SpecifiedCubemap;
			S->SetCubemap(Cube);
		}
		S->SetIntensity(1.6f);
		S->RecaptureSky();
	}

	// Тёплая дымка к горизонту
	AExponentialHeightFog* Fog = World->SpawnActor<AExponentialHeightFog>(FVector(0, 0, -200), FRotator::ZeroRotator, P);
	if (UExponentialHeightFogComponent* F = Fog->GetComponent())
	{
		F->SetFogDensity(0.02f);
		F->SetFogHeightFalloff(0.1f);
		F->SetFogInscatteringColor(FLinearColor(0.5f, 0.44f, 0.4f));
		F->SetStartDistance(2500.f);
		F->SetFogMaxOpacity(0.75f);
		F->SetFogCutoffDistance(190000.f); // небесную сферу (радиус 2 км) туман не трогает
	}
}

// ---------------------------------------------------------------- город

UStaticMeshComponent* ARTIsland::Place(UStaticMesh* Mesh, const FVector& Location, float Yaw, const FVector& Scale, UMaterialInterface* Material)
{
	if (!Mesh) return nullptr;
	UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(this);
	C->SetStaticMesh(Mesh);
	C->SetMobility(EComponentMobility::Static);
	C->SetupAttachment(RootComponent);
	C->SetWorldLocationAndRotation(Location, FRotator(0, Yaw, 0));
	C->SetWorldScale3D(Scale);
	C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	if (Material)
	{
		for (int32 I = 0; I < Mesh->GetStaticMaterials().Num(); ++I) C->SetMaterial(I, Material);
	}
	C->RegisterComponent();
	return C;
}

void ARTIsland::BuildCity(const TArray<FRTClearing>& Clear)
{
	FRandomStream Rng(42);
	UStaticMesh* Cube = EngineCube();
	UMaterialInterface* Walls[4] = { Mat(TEXT("MI_RT_Building_0")), Mat(TEXT("MI_RT_Building_1")), Mat(TEXT("MI_RT_Building_2")), Mat(TEXT("MI_RT_Building_3")) };
	UMaterialInterface* Roof = Mat(TEXT("MI_RT_Roof"));
	UMaterialInterface* Rust = Mat(TEXT("MI_RT_Rust"));
	UStaticMesh* Cylinder = LoadObject<UStaticMesh>(nullptr, TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));

	// Кубик /Engine/BasicShapes/Cube — 1 м с центром посередине
	auto Box = [&](double X, double Y, double Z, double W, double H, double D, UMaterialInterface* M, float Roll = 0.f)
	{
		UStaticMeshComponent* C = Place(Cube, RT::ToUE(X, Y + H / 2, Z), 0.f, FVector(W, D, H), M);
		if (C && Roll != 0.f) C->SetWorldRotation(FRotator(0, 0, Roll));
		return C;
	};

	for (int32 Cx = -55; Cx <= 55; Cx += 22)
	{
		for (int32 Cz = -77; Cz <= 77; Cz += 22)
		{
			const double Corners[4] = { RT::GroundHeight(Cx - 6, Cz - 6), RT::GroundHeight(Cx + 6, Cz - 6), RT::GroundHeight(Cx - 6, Cz + 6), RT::GroundHeight(Cx + 6, Cz + 6) };
			double Lo = Corners[0], Hi = Corners[0];
			for (double H : Corners) { Lo = FMath::Min(Lo, H); Hi = FMath::Max(Hi, H); }
			if (Lo < 0.15 || Hi > 3.5) continue;
			if (FMath::Abs(Cx - RT::ChannelX(Cz)) < 16) continue;
			if (Near(Cx, Cz, Clear)) continue;
			if (Rng.FRand() < 0.2f) continue;

			const double W = 7 + Rng.FRand() * 5;
			const double D = 7 + Rng.FRand() * 5;
			const int32 Floors = 2 + Rng.RandRange(0, 2);
			const double H = Floors * 3.5 + 0.6;
			const double Base = Lo - 0.6;
			UMaterialInterface* Wall = Walls[Rng.RandRange(0, 3)];
			Box(Cx, Base, Cz, W, H, D, Wall);
			Box(Cx, Base + H, Cz, W + 0.3, 0.5, D + 0.3, Roof); // парапет
			Colliders.Add({ Cx - W / 2, Cx + W / 2, Cz - D / 2, Cz + D / 2, Base + H });

			const float R = Rng.FRand();
			if (R < 0.35f)
			{
				// обрушенный верхний этаж
				const double Bw = W * (0.45 + Rng.FRand() * 0.2);
				const double Bh = 2 + Rng.FRand() * 2.5;
				Box(Cx + (Rng.FRand() - 0.5) * (W - Bw), Base + H - 0.3, Cz, Bw, Bh, D * 0.7, Wall, (Rng.FRand() - 0.5) * 20.f);
			}
			else if (R < 0.75f && Cylinder)
			{
				// бак для воды на крыше
				Place(Cylinder, RT::ToUE(Cx + (Rng.FRand() - 0.5) * (W - 3), Base + H + 0.5, Cz + (Rng.FRand() - 0.5) * (D - 3)), 0.f, FVector(1.8, 1.8, 1.8), Rust);
			}
		}
	}

	// Контейнеры вдоль западного берега канала
	UMaterialInterface* Containers[4] = { Mat(TEXT("MI_RT_Container_0")), Mat(TEXT("MI_RT_Container_1")), Mat(TEXT("MI_RT_Container_2")), Mat(TEXT("MI_RT_Container_3")) };
	for (int32 Z = -62; Z <= 62; Z += 8)
	{
		const double X = RT::ChannelX(Z) - 13;
		const double G = RT::GroundHeight(X, Z);
		if (G < 0.3 || G > 1.2 || Near(X, Z, Clear) || Rng.FRand() < 0.4f) continue;
		const bool bStacked = Rng.FRand() < 0.3f;
		Box(X, G, Z, 2.44, 2.6, 6.06, Containers[Rng.RandRange(0, 3)]);
		if (bStacked)
		{
			UStaticMeshComponent* Top = Place(Cube, RT::ToUE(X + 0.2, G + 3.9, Z + 0.3), 3.f, FVector(2.44, 6.06, 2.6), Containers[Rng.RandRange(0, 3)]);
			(void)Top;
		}
		Colliders.Add({ X - 1.25, X + 1.25, Z - 3.0, Z + 3.0, G + (bStacked ? 5.2 : 2.6) });
	}
}

// ---------------------------------------------------------------- мусор и детали (модели Poly Haven)

UStaticMesh* ARTIsland::PropMesh(const FString& Name)
{
	IAssetRegistry& Registry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
	TArray<FAssetData> Assets;
	Registry.GetAssetsByPath(FName(*(TEXT("/Game/RustTide/Props/") + Name)), Assets, true);
	UStaticMesh* Best = nullptr;
	int32 BestTris = -1;
	for (const FAssetData& A : Assets)
	{
		if (A.AssetClassPath != UStaticMesh::StaticClass()->GetClassPathName()) continue;
		// в наборе может быть несколько частей: берём самую подробную
		UStaticMesh* M = Cast<UStaticMesh>(A.GetAsset());
		const int32 Tris = M && M->GetRenderData() ? M->GetNumTriangles(0) : 0;
		if (M && Tris > BestTris)
		{
			Best = M;
			BestTris = Tris;
		}
	}
	return Best;
}

void ARTIsland::BuildProps(const TArray<FRTClearing>& Clear)
{
	FRandomStream Rng(7);
	const FVector One(1, 1, 1);

	// Брошенные машины под брезентом на дорогах
	if (UStaticMesh* Car = PropMesh(TEXT("covered_car")))
	{
		for (int32 I = 0; I < 14; ++I)
		{
			const bool bAlongX = Rng.FRand() < 0.5f;
			const double Line = FMath::RoundToDouble((Rng.FRand() - 0.5) * 6) * 22;
			const double T = (Rng.FRand() - 0.5) * 140;
			const double X = bAlongX ? T : Line + (Rng.FRand() - 0.5) * 3;
			const double Z = bAlongX ? Line + (Rng.FRand() - 0.5) * 3 : T;
			const double G = RT::GroundHeight(X, Z);
			if (G < 0.3 || G > 1.6 || Near(X, Z, Clear) || FMath::Abs(X - RT::ChannelX(Z)) < 12) continue;
			Place(Car, RT::ToUE(X, G, Z), (bAlongX ? 0.f : 90.f) + (Rng.FRand() - 0.5f) * 30.f, One);
			const double Hx = bAlongX ? 2.3 : 1.0;
			const double Hz = bAlongX ? 1.0 : 2.3;
			Colliders.Add({ X - Hx, X + Hx, Z - Hz, Z + Hz, G + 1.5 });
		}
	}

	// Бетонные блоки поперёк улиц — укрытия
	UStaticMesh* Barriers[2] = { PropMesh(TEXT("concrete_road_barrier")), PropMesh(TEXT("concrete_road_barrier_02")) };
	for (int32 I = 0; I < 26; ++I)
	{
		const double X = (Rng.FRand() - 0.5) * 150;
		const double Z = FMath::RoundToDouble((Rng.FRand() - 0.5) * 6) * 22 + (Rng.FRand() - 0.5) * 2;
		const double G = RT::GroundHeight(X, Z);
		if (G < 0.3 || G > 2 || Near(X, Z, Clear) || FMath::Abs(X - RT::ChannelX(Z)) < 10) continue;
		Place(Barriers[I % 2], RT::ToUE(X, G, Z), 90.f + (Rng.FRand() - 0.5f) * 25.f, One);
		Colliders.Add({ X - 0.4, X + 0.4, Z - 1.6, Z + 1.6, G + 1.0 });
	}

	// Мелочь у стен и контейнеров: бочки, ящики, покрышки, канистры, баллоны
	const TCHAR* Clutter[] = { TEXT("Barrel_01"), TEXT("Barrel_02"), TEXT("barrel_03"), TEXT("old_military_crate"), TEXT("wooden_military_crate"),
		TEXT("ammo_box"), TEXT("old_tyre"), TEXT("metal_jerrycan_green"), TEXT("propane_tank"), TEXT("old_military_compressor"), TEXT("utility_box_01"), TEXT("fire_hydrant") };
	TArray<UStaticMesh*> ClutterMeshes;
	for (const TCHAR* N : Clutter)
	{
		if (UStaticMesh* M = PropMesh(N)) ClutterMeshes.Add(M);
	}
	for (const RT::FCollider C : TArray<RT::FCollider>(Colliders))
	{
		if (ClutterMeshes.Num() == 0) break;
		const int32 Count = Rng.RandRange(1, 4);
		for (int32 K = 0; K < Count; ++K)
		{
			const int32 Side = Rng.RandRange(0, 3);
			const double Along = Rng.FRand();
			const double X = Side == 0 ? C.MinX - 0.7 : Side == 1 ? C.MaxX + 0.7 : FMath::Lerp(C.MinX, C.MaxX, Along);
			const double Z = Side == 2 ? C.MinZ - 0.7 : Side == 3 ? C.MaxZ + 0.7 : FMath::Lerp(C.MinZ, C.MaxZ, Along);
			const double G = RT::GroundHeight(X, Z);
			if (G < 0.2 || Near(X, Z, Clear)) continue;
			Place(ClutterMeshes[Rng.RandRange(0, ClutterMeshes.Num() - 1)], RT::ToUE(X, G, Z), Rng.FRand() * 360.f, One);
		}
	}

	// Фонари вдоль дорог и опоры ЛЭП
	UStaticMesh* Lamp = PropMesh(TEXT("street_lamp_01"));
	UStaticMesh* Pole = PropMesh(TEXT("modular_electricity_poles"));
	for (int32 I = 0; I < 24; ++I)
	{
		const double X = FMath::RoundToDouble((Rng.FRand() - 0.5) * 6) * 22 + 3.8;
		const double Z = (Rng.FRand() - 0.5) * 150;
		const double G = RT::GroundHeight(X, Z);
		if (G < 0.3 || G > 2 || Near(X, Z, Clear) || FMath::Abs(X - RT::ChannelX(Z)) < 10) continue;
		Place(I % 3 == 0 ? Pole : Lamp, RT::ToUE(X, G - 0.1, Z), Rng.FRand() * 360.f, One);
	}

	// Камни по береговой линии
	UStaticMesh* Rocks[3] = { PropMesh(TEXT("coast_rocks_01")), PropMesh(TEXT("coast_rocks_02")), PropMesh(TEXT("coast_land_rocks_02")) };
	for (int32 I = 0; I < 70; ++I)
	{
		const double A = Rng.FRand() * UE_DOUBLE_TWO_PI;
		const double R = 84 + Rng.FRand() * 12;
		const double X = FMath::Cos(A) * R;
		const double Z = FMath::Sin(A) * R;
		const float S = 0.6f + Rng.FRand() * 0.8f;
		Place(Rocks[I % 3], RT::ToUE(X, RT::GroundHeight(X, Z) - 0.4, Z), Rng.FRand() * 360.f, FVector(S));
	}

	// Причал у канала и буи на воде
	if (UStaticMesh* Pier = PropMesh(TEXT("modular_wooden_pier")))
	{
		for (int32 K = 0; K < 3; ++K)
		{
			const double Z = 30 + K * 4.0;
			Place(Pier, RT::ToUE(RT::ChannelX(Z) - 7.5, -0.2, Z), 90.f, One);
		}
	}
	if (UStaticMesh* Buoy = PropMesh(TEXT("ocean_buoy")))
	{
		for (int32 K = 0; K < 8; ++K)
		{
			const double A = K / 8.0 * UE_DOUBLE_TWO_PI + 0.3;
			Place(Buoy, RT::ToUE(FMath::Cos(A) * 108, -0.5, FMath::Sin(A) * 108), Rng.FRand() * 360.f, One);
		}
	}
}
