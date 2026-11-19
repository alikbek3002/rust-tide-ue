#include "RTTarget.h"
#include "RTWorld.h"
#include "RTTide.h"
#include "RTEffects.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Materials/MaterialInterface.h"
#include "EngineUtils.h"

int32 ARTTarget::DestroyedTotal = 0;

namespace
{
	constexpr double DirectDamage = 40;
	constexpr double SplashRadius = 4.5;
	constexpr double SplashDamage = 22;
	constexpr double Respawn = 6;

	UMaterialInterface* Mat(const TCHAR* Name)
	{
		return LoadObject<UMaterialInterface>(nullptr, *FString::Printf(TEXT("/Game/RustTide/Materials/%s.%s"), Name, Name));
	}
	UStaticMesh* Shape(const TCHAR* Name)
	{
		return LoadObject<UStaticMesh>(nullptr, *FString::Printf(TEXT("/Engine/BasicShapes/%s.%s"), Name, Name));
	}
}

ARTTarget::ARTTarget()
{
	PrimaryActorTick.bCanEverTick = true;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
}

UStaticMeshComponent* ARTTarget::Part(UStaticMesh* Mesh, const FVector& Loc, const FVector& Scale, const FRotator& Rot, UMaterialInterface* M)
{
	UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(this);
	C->SetStaticMesh(Mesh);
	C->SetupAttachment(RootComponent);
	C->SetRelativeLocationAndRotation(Loc, Rot);
	C->SetRelativeScale3D(Scale);
	C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	if (M) C->SetMaterial(0, M);
	C->RegisterComponent();
	return C;
}

void ARTTarget::Setup(ERTTargetKind InKind, double InX, double InZ)
{
	Kind = InKind;
	HomeX = InX;
	HomeZ = InZ;
	Radius = Kind == ERTTargetKind::Barge ? 4 : 3;
	UStaticMesh* Cube = Shape(TEXT("Cube"));
	UStaticMesh* Cyl = Shape(TEXT("Cylinder"));
	UMaterialInterface* Burnt = Mat(TEXT("MI_RT_Burnt"));
	UMaterialInterface* Steel = Mat(TEXT("MI_RT_Rust"));
	UMaterialInterface* Flag = Mat(TEXT("MI_RT_Flag"));
	UMaterialInterface* Pole = Mat(TEXT("MI_RT_Roof"));

	// Размеры кубика и цилиндра — 1 м, центр посередине
	if (Kind == ERTTargetKind::Wreck)
	{
		const FRotator Tilt(3, 0, 7);
		Part(Cube, FVector(0, 0, 75), FVector(5.6, 3.3, 1.1), Tilt, Burnt);
		Part(Cube, FVector(210, 0, 140), FVector(2.2, 2.6, 0.5), FRotator(-28, 0, 7), Burnt);
		for (int32 Side : { -1, 1 })
		{
			Part(Cube, FVector(0, Side * 165, 48), FVector(5.8, 0.7, 0.95), Tilt, Steel);
		}
		Part(Cyl, FVector(-30, 20, 165), FVector(2.2, 2.2, 0.75), FRotator(5, 45, -8), Burnt);
		Part(Cyl, FVector(140, 140, 185), FVector(0.28, 0.28, 3.2), FRotator(-80, 45, 0), Steel);
	}
	else
	{
		Part(Cube, FVector(0, 0, 60), FVector(10.5, 4.6, 1.5), FRotator::ZeroRotator, Steel);
		Part(Cube, FVector(0, 0, 140), FVector(10.6, 4.8, 0.2), FRotator::ZeroRotator, Burnt);
		Part(Cube, FVector(-360, 0, 250), FVector(2.5, 2.9, 2.1), FRotator::ZeroRotator, Mat(TEXT("MI_RT_Building_0")));
		Part(Cube, FVector(130, 0, 270), FVector(5.2, 2.4, 2.4), FRotator::ZeroRotator, Mat(TEXT("MI_RT_Container_0")));
	}
	// Флажок, чтобы цель было видно издалека
	const double FlagY = Kind == ERTTargetKind::Barge ? 360 : 210;
	Part(Cyl, FVector(0, 0, FlagY + 150), FVector(0.1, 0.1, 3), FRotator::ZeroRotator, Pole);
	Part(Cube, FVector(0, 55, FlagY + 265), FVector(0.04, 1.1, 0.65), FRotator::ZeroRotator, Flag);
	SetActorRotation(FRotator(0, HomeX * 40, 0));
}

FVector ARTTarget::Center() const
{
	return GetActorLocation() + FVector(0, 0, (Kind == ERTTargetKind::Barge ? 1.6 : 1.2) * RT::M);
}

void ARTTarget::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	ARTTide* Tide = ARTTide::Get(this);
	const double Time = Tide ? Tide->Time : GetWorld()->GetTimeSeconds();
	if (Kind == ERTTargetKind::Barge)
	{
		// Дрейфует вдоль канала и качается на волне
		const double Z = HomeZ + FMath::Sin(Time * 0.08) * 22;
		const double X = RT::ChannelX(Z);
		const double Y = (Tide ? Tide->WaterY(X, Z) : 0) - 0.35;
		const double Dir = FMath::Cos(Time * 0.08) >= 0 ? 1 : -1;
		const double Slope = (7.0 / 26) * FMath::Cos(Z / 26);
		const double Amp = Tide ? Tide->WaveAmp() : 1;
		const double Yaw = FMath::RadiansToDegrees(FMath::Atan2(Dir, Slope * Dir));
		SetActorLocationAndRotation(RT::ToUE(X, Y, Z), FRotator(FMath::Sin(Time * 0.9) * 3 * Amp, Yaw, FMath::Sin(Time * 1.3) * 2.3 * Amp));
	}
	else
	{
		SetActorLocation(RT::ToUE(HomeX, RT::GroundHeight(HomeX, HomeZ) - 0.1, HomeZ));
	}

	if (!bAlive)
	{
		RespawnT -= DeltaSeconds;
		BurnTimer -= DeltaSeconds;
		const double WaterY = Tide ? Tide->WaterY(HomeX, HomeZ) : -10;
		if (BurnTimer <= 0 && WaterY * RT::M < GetActorLocation().Z + 100)
		{
			BurnTimer = 0.05;
			if (ARTEffects* Fx = ARTEffects::Get(this)) Fx->Burn(Center());
		}
		if (RespawnT <= 0)
		{
			bAlive = true;
			Hp = MaxHp;
			SpawnAnim = 0;
			SetActorHiddenInGame(false);
		}
	}
	SpawnAnim = FMath::Min(1.0, SpawnAnim + DeltaSeconds * 2);
	HitPulse = FMath::Max(0.0, HitPulse - DeltaSeconds * 5);
	SetActorScale3D(FVector(SpawnAnim * (1 + HitPulse * 0.05)));
}

void ARTTarget::Damage(double Amount)
{
	Hp -= Amount;
	HitPulse = 1;
	if (Hp <= 0 && bAlive)
	{
		bAlive = false;
		RespawnT = Respawn;
		SetActorHiddenInGame(true);
		DestroyedTotal++;
		if (ARTEffects* Fx = ARTEffects::Get(this)) Fx->Explosion(Center(), true);
	}
}

bool ARTTarget::ApplyExplosion(UWorld* World, const FVector& At, ARTTarget* Direct, int32& OutDestroyed)
{
	bool bHit = false;
	OutDestroyed = 0;
	for (TActorIterator<ARTTarget> It(World); It; ++It)
	{
		ARTTarget* T = *It;
		if (!T->bAlive) continue;
		const double D = FVector::Dist(T->Center(), At) / RT::M;
		const double Dmg = T == Direct ? DirectDamage : D < SplashRadius ? SplashDamage * (1 - D / SplashRadius) : 0;
		if (Dmg <= 0) continue;
		bHit = true;
		T->Damage(Dmg);
		if (!T->bAlive) OutDestroyed++;
	}
	return bHit;
}

ARTTarget* ARTTarget::HitTest(UWorld* World, const FVector& P)
{
	for (TActorIterator<ARTTarget> It(World); It; ++It)
	{
		if (It->bAlive && FVector::Dist(It->Center(), P) < It->Radius * RT::M) return *It;
	}
	return nullptr;
}
