#include "RTShell.h"
#include "RTWorld.h"
#include "RTTide.h"
#include "RTIsland.h"
#include "RTTarget.h"
#include "RTKrab.h"
#include "RTEffects.h"
#include "Components/StaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"

#define LOCTEXT_NAMESPACE "RustTide"

namespace
{
	constexpr double Gravity = 9.81;
}

ARTShell::ARTShell()
{
	PrimaryActorTick.bCanEverTick = true;
	Tracer = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Tracer"));
	RootComponent = Tracer;
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cyl(TEXT("/Engine/BasicShapes/Cylinder.Cylinder"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> Hot(TEXT("/Game/RustTide/Materials/MI_RT_Tracer.MI_RT_Tracer"));
	if (Cyl.Succeeded()) Tracer->SetStaticMesh(Cyl.Object);
	if (Hot.Succeeded()) Tracer->SetMaterial(0, Hot.Object);
	// Цилиндр 1 м стоит по Z: кладём вдоль X и делаем тонким и длинным
	Tracer->SetRelativeScale3D(FVector(0.14, 0.14, 1.4));
	Tracer->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Tracer->SetCastShadow(false);

	Glow = CreateDefaultSubobject<UPointLightComponent>(TEXT("Glow"));
	Glow->SetupAttachment(Tracer);
	Glow->SetIntensity(800.f);
	Glow->SetLightColor(FLinearColor(1.f, 0.6f, 0.25f));
	Glow->SetAttenuationRadius(600.f);
	Glow->SetCastShadows(false);
}

ARTShell* ARTShell::Launch(UWorld* World, const FVector& Pos, const FVector& VelocityMps, ARTKrab* Owner)
{
	FActorSpawnParameters P;
	P.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ARTShell* S = World->SpawnActor<ARTShell>(Pos, VelocityMps.Rotation() + FRotator(-90, 0, 0), P);
	if (S)
	{
		S->Vel = VelocityMps;
		S->Shooter = Owner;
		if (Owner) S->Damage = Owner->Spec().Damage;
	}
	return S;
}

void ARTShell::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	const int32 Steps = 6;
	const double H = FMath::Min(DeltaSeconds, 0.05f) / Steps;
	FVector P = GetActorLocation();
	for (int32 I = 0; I < Steps; ++I)
	{
		Vel.Z -= Gravity * H;
		P += Vel * H * RT::M;
		Age += H;
		SetActorLocation(P);
		if (Collide() || Age > 5)
		{
			Destroy();
			return;
		}
	}
	// Цилиндр смотрит по своей оси Z вдоль полёта
	SetActorRotation(FRotationMatrix::MakeFromZ(Vel.GetSafeNormal()).Rotator());
	if (ARTEffects* Fx = ARTEffects::Get(this)) Fx->Tracer(P);
}

bool ARTShell::Collide()
{
	const FVector P = GetActorLocation();
	const double X = P.X / RT::M, Y = P.Z / RT::M, Z = P.Y / RT::M;
	// Своя машина снаряд не ловит: он вылетает из ствола внутри её сферы
	if (ARTKrab* Vehicle = ARTKrab::HitTest(GetWorld(), P, Shooter.Get()))
	{
		Impact(P, false, nullptr, Vehicle);
		return true;
	}
	if (ARTTarget* Direct = ARTTarget::HitTest(GetWorld(), P))
	{
		Impact(P, false, Direct, nullptr);
		return true;
	}
	ARTIsland* Island = ARTIsland::Get(this);
	if (Island && RT::InsideCollider(X, Y, Z, Island->Colliders))
	{
		Impact(P, false, nullptr, nullptr);
		return true;
	}
	const double G = RT::GroundHeight(X, Z);
	ARTTide* Tide = ARTTide::Get(this);
	const double W = Tide ? Tide->WaterY(X, Z) : -100;
	if (W > G && Y < W)
	{
		Impact(RT::ToUE(X, W, Z), true, nullptr, nullptr);
		return true;
	}
	if (Y < G)
	{
		Impact(RT::ToUE(X, G, Z), false, nullptr, nullptr);
		return true;
	}
	return false;
}

void ARTShell::Impact(const FVector& At, bool bWater, ARTTarget* Direct, ARTKrab* DirectVehicle)
{
	if (ARTEffects* Fx = ARTEffects::Get(this))
	{
		if (bWater) Fx->Splash(At);
		else Fx->Explosion(At, false);
	}
	// Урон считает только сервер. На подключившихся телефонах снаряд — картинка: летит и взрывается так же, но никого не ранит
	const bool bAuth = GetWorld()->GetNetMode() != NM_Client;
	int32 Destroyed = 0;
	const bool bDamaged = bAuth && ARTTarget::ApplyExplosion(GetWorld(), At, Direct, Destroyed);
	int32 Killed = 0;
	const bool bHitVehicle = bAuth && ARTKrab::ApplyExplosion(GetWorld(), At, DirectVehicle, Shooter.Get(), Damage, Killed);

	// Камеру игрока трясёт от любого разрыва рядом, чей бы ни был снаряд
	for (TActorIterator<ARTKrab> It(GetWorld()); It; ++It)
	{
		if (It->bPlayerControlled) It->AddShake(At);
	}
	if (Shooter && bAuth)
	{
		if (Destroyed + Killed > 0) Shooter->Notify(LOCTEXT("Destroyed", "Уничтожено"), true);
		else if ((bDamaged || bHitVehicle) && !bWater) Shooter->Notify(LOCTEXT("Hit", "Попадание"), true);
	}
}

#undef LOCTEXT_NAMESPACE
