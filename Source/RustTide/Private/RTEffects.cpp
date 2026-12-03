#include "RTEffects.h"
#include "RTWorld.h"
#include "RTAudio.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/PointLightComponent.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Camera/PlayerCameraManager.h"

namespace
{
	double Rand(double A, double B) { return A + FMath::FRand() * (B - A); }

	const FLinearColor FireHot(4.f, 2.2f, 0.7f);
	const FLinearColor FireCool(0.6f, 0.12f, 0.03f);
}

ARTEffects::ARTEffects()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PostPhysics;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));

	// Дым и огонь — плоские квадраты с мягким пятном, повёрнутые к камере (шары давали жёсткие круги на весь экран)
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Quad(TEXT("/Engine/BasicShapes/Plane.Plane"));
	static ConstructorHelpers::FObjectFinder<UStaticMesh> Cube(TEXT("/Engine/BasicShapes/Cube.Cube"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> SmokeMat(TEXT("/Game/RustTide/Materials/M_RT_FX_Smoke.M_RT_FX_Smoke"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> FireMat(TEXT("/Game/RustTide/Materials/M_RT_FX_Fire.M_RT_FX_Fire"));
	static ConstructorHelpers::FObjectFinder<UMaterialInterface> DebrisMat(TEXT("/Game/RustTide/Materials/MI_RT_Roof.MI_RT_Roof"));

	auto MakeIsm = [this](const TCHAR* Name, UStaticMesh* Mesh, UMaterialInterface* Mat, bool bShadow)
	{
		UInstancedStaticMeshComponent* C = CreateDefaultSubobject<UInstancedStaticMeshComponent>(Name);
		C->SetupAttachment(RootComponent);
		C->SetStaticMesh(Mesh);
		if (Mat) C->SetMaterial(0, Mat);
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->SetCastShadow(bShadow);
		C->SetMobility(EComponentMobility::Movable);
		C->NumCustomDataFloats = 4;
		C->bUseDefaultCollision = false;
		C->SetBoundsScale(1.f);
		return C;
	};
	SmokeMesh = MakeIsm(TEXT("Smoke"), Quad.Object, SmokeMat.Object, false);
	FireMesh = MakeIsm(TEXT("Fire"), Quad.Object, FireMat.Object, false);
	DebrisMesh = MakeIsm(TEXT("Debris"), Cube.Object, DebrisMat.Object, true);

	for (int32 I = 0; I < 3; ++I)
	{
		UPointLightComponent* L = CreateDefaultSubobject<UPointLightComponent>(*FString::Printf(TEXT("Flash%d"), I));
		L->SetupAttachment(RootComponent);
		L->SetIntensity(0.f);
		L->SetAttenuationRadius(4000.f);
		L->SetLightColor(FLinearColor(1.f, 0.62f, 0.3f));
		L->SetCastShadows(false);
		Lights.Add(L);
	}
}

ARTEffects* ARTEffects::Get(const UObject* WorldContext)
{
	UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	if (!World) return nullptr;
	TActorIterator<ARTEffects> It(World);
	return It ? *It : nullptr;
}

void ARTEffects::InitPool(FPool& Pool, UInstancedStaticMeshComponent* Mesh, int32 Count)
{
	Pool.Mesh = Mesh;
	Pool.Items.SetNum(Count);
	Pool.Xf.Init(FTransform(FQuat::Identity, FVector(0, 0, -100000), FVector::ZeroVector), Count);
	Pool.Custom.Init(0.f, Count * 4);
	Mesh->ClearInstances();
	Mesh->AddInstances(Pool.Xf, false, true, false);
}

FRTParticle& ARTEffects::Spawn(FPool& Pool)
{
	if (!Pool.Mesh)
	{
		if (&Pool == &Smoke) { InitPool(Smoke, SmokeMesh, 900); Smoke.bBillboard = true; }
		else if (&Pool == &Fire) { InitPool(Fire, FireMesh, 500); Fire.bBillboard = true; }
		else InitPool(Debris, DebrisMesh, 160);
	}
	FRTParticle& P = Pool.Items[Pool.Cursor];
	Pool.Cursor = (Pool.Cursor + 1) % Pool.Items.Num();
	P = FRTParticle();
	P.Rot = FRotator(FMath::FRand() * 360, FMath::FRand() * 360, 0);
	return P;
}

void ARTEffects::UpdatePool(FPool& Pool, float Dt)
{
	if (!Pool.Mesh) return;
	FVector CamLoc = FVector::ZeroVector;
	if (Pool.bBillboard)
	{
		const APlayerController* PC = GetWorld()->GetFirstPlayerController();
		if (PC && PC->PlayerCameraManager) CamLoc = PC->PlayerCameraManager->GetCameraLocation();
	}
	for (int32 I = 0; I < Pool.Items.Num(); ++I)
	{
		FRTParticle& Q = Pool.Items[I];
		float* C = &Pool.Custom[I * 4];
		if (Q.Life <= 0)
		{
			Pool.Xf[I].SetScale3D(FVector::ZeroVector);
			C[0] = 0;
			continue;
		}
		Q.Life -= Dt;
		Q.V.Z -= Q.Gravity * RT::M * Dt;
		Q.V *= FMath::Max(0.0, 1.0 - Q.Drag * Dt);
		Q.P += Q.V * Dt;
		Q.Rot += Q.Spin * Dt;
		if (Q.bBounce)
		{
			const double G = RT::GroundHeight(Q.P.X / RT::M, Q.P.Y / RT::M) * RT::M + 10;
			if (Q.P.Z < G)
			{
				Q.P.Z = G;
				Q.V = FVector(Q.V.X * 0.5, Q.V.Y * 0.5, FMath::Abs(Q.V.Z) * 0.3);
				Q.Spin *= 0.6;
			}
		}
		const double K = FMath::Max(0.0, Q.Life / Q.MaxLife); // 1 → 0
		const double Age = 1 - K;
		const double S = Q.Size * (1 + Age * Q.Grow) * (Q.bBounce ? FMath::Min(1.0, Q.Life * 2) : 1.0);
		if (Pool.bBillboard)
		{
			// Нормаль квадрата (ось Z) смотрит в камеру, вокруг неё клуб медленно крутится
			const FVector ToCam = (CamLoc - Q.P).GetSafeNormal(1e-4, FVector::UpVector);
			const FQuat Face = FRotationMatrix::MakeFromZ(ToCam).ToQuat() * FQuat(FVector::UpVector, FMath::DegreesToRadians(Q.Rot.Yaw));
			Pool.Xf[I] = FTransform(Face, Q.P, FVector(S * 1.7));
		}
		else
		{
			Pool.Xf[I] = FTransform(Q.Rot, Q.P, FVector(S));
		}
		const FLinearColor Col = FMath::Lerp(Q.From, Q.To, (float)Age);
		C[0] = Q.Alpha * FMath::Min(1.0, Age * 8) * K;
		C[1] = Col.R;
		C[2] = Col.G;
		C[3] = Col.B;
	}
	Pool.Mesh->BatchUpdateInstancesTransforms(0, Pool.Xf, true, false, true);
	Pool.Mesh->SetCustomData(0, Pool.Items.Num() - 1, Pool.Custom, true);
}

void ARTEffects::Flash(const FVector& At, double Peak)
{
	if (LightT.Num() != Lights.Num())
	{
		LightT.Init(0, Lights.Num());
		LightPeak.Init(0, Lights.Num());
	}
	Lights[LightCursor]->SetWorldLocation(At + FVector(0, 0, 100));
	LightT[LightCursor] = 0.18;
	LightPeak[LightCursor] = Peak;
	LightCursor = (LightCursor + 1) % Lights.Num();
}

void ARTEffects::Explosion(const FVector& At, bool bBig)
{
	if (ARTAudio* Audio = ARTAudio::Get(this)) Audio->Play(ERTSound::Explosion, At, bBig ? 1.f : 0.75f);
	const double K = bBig ? 1.8 : 1.0;
	Flash(At, bBig ? 45000 : 22000);
	// огненный шар
	for (int32 I = 0; I < 8; ++I)
	{
		FRTParticle& P = Spawn(Fire);
		P.P = At + FVector(Rand(-80, 80), Rand(-80, 80), Rand(50, 180));
		P.V = FVector(0, 0, Rand(100, 300));
		P.Life = P.MaxLife = Rand(0.3, 0.5);
		P.Size = Rand(1.4, 2.4) * K;
		P.Alpha = 0.6;
		P.Grow = 0.6;
		P.From = FireHot;
		P.To = FireCool;
	}
	for (int32 I = 0; I < 22 * K; ++I)
	{
		FRTParticle& P = Spawn(Fire);
		const double A = FMath::FRand() * UE_DOUBLE_TWO_PI;
		const double S = Rand(200, 700) * K;
		P.P = At + FVector(0, 0, 50);
		P.V = FVector(FMath::Cos(A) * S, FMath::Sin(A) * S, Rand(100, 600) * K);
		P.Life = P.MaxLife = Rand(0.35, 0.7);
		P.Size = Rand(0.9, 1.8) * K;
		P.Grow = 0.8;
		P.Drag = 3;
		P.From = FireHot;
		P.To = FireCool;
	}
	// искры
	for (int32 I = 0; I < 26 * K; ++I)
	{
		FRTParticle& P = Spawn(Fire);
		P.P = At + FVector(0, 0, 40);
		P.V = FVector(Rand(-1400, 1400), Rand(-1400, 1400), Rand(400, 1600));
		P.Life = P.MaxLife = Rand(0.4, 0.9);
		P.Size = 0.12;
		P.Gravity = 18;
		P.From = FLinearColor(5, 3, 1);
		P.To = FLinearColor(1, 0.3f, 0.05f);
	}
	// чёрный дым
	for (int32 I = 0; I < 12 * K; ++I)
	{
		FRTParticle& P = Spawn(Smoke);
		const double A = FMath::FRand() * UE_DOUBLE_TWO_PI;
		const double S = Rand(50, 300);
		P.P = At + FVector(Rand(-100, 100), Rand(-100, 100), Rand(30, 150));
		P.V = FVector(FMath::Cos(A) * S, FMath::Sin(A) * S, Rand(150, 400));
		P.Life = P.MaxLife = Rand(2.5, 5);
		P.Size = Rand(1.3, 2.0) * K;
		P.Grow = 1.3;
		P.Drag = 0.8;
		P.Alpha = 0.5;
		const float Shade = Rand(0.03, 0.08);
		P.From = FLinearColor(Shade, Shade * 0.95f, Shade * 0.9f);
		P.To = FLinearColor(0.2f, 0.19f, 0.18f);
	}
	// пыль кольцом по земле
	for (int32 I = 0; I < 18; ++I)
	{
		FRTParticle& P = Spawn(Smoke);
		const double A = I / 18.0 * UE_DOUBLE_TWO_PI;
		P.P = At + FVector(0, 0, 30);
		P.V = FVector(FMath::Cos(A) * 700, FMath::Sin(A) * 700, 40);
		P.Life = P.MaxLife = 1.6;
		P.Size = 1.2;
		P.Grow = 1.2;
		P.Drag = 2.2;
		P.Alpha = 0.3;
		P.From = P.To = FLinearColor(0.3f, 0.26f, 0.2f);
	}
	// обломки
	for (int32 I = 0; I < (bBig ? 26 : 12); ++I)
	{
		FRTParticle& P = Spawn(Debris);
		const double A = FMath::FRand() * UE_DOUBLE_TWO_PI;
		const double S = Rand(300, 900) * K;
		P.P = At + FVector(0, 0, 30);
		P.V = FVector(FMath::Cos(A) * S, FMath::Sin(A) * S, Rand(500, 1200) * K);
		P.Life = P.MaxLife = Rand(2.5, 4);
		P.Size = Rand(0.12, 0.35);
		P.Gravity = 20;
		P.bBounce = true;
		P.Spin = FRotator(Rand(-500, 500), Rand(-500, 500), Rand(-500, 500));
	}
}

void ARTEffects::Splash(const FVector& At)
{
	if (ARTAudio* Audio = ARTAudio::Get(this)) Audio->Play(ERTSound::Splash, At);
	for (int32 I = 0; I < 22; ++I)
	{
		FRTParticle& P = Spawn(Smoke);
		const double A = FMath::FRand() * UE_DOUBLE_TWO_PI;
		const double S = Rand(0, 220);
		P.P = At;
		P.V = FVector(FMath::Cos(A) * S, FMath::Sin(A) * S, Rand(700, 1700));
		P.Life = P.MaxLife = Rand(1.1, 1.8);
		P.Size = Rand(0.8, 1.8);
		P.Grow = 1.4;
		P.Gravity = 9.8;
		P.Drag = 0.4;
		P.Alpha = 0.55;
		P.From = FLinearColor(0.86f, 0.9f, 0.88f);
		P.To = FLinearColor(0.7f, 0.75f, 0.74f);
	}
	for (int32 I = 0; I < 16; ++I)
	{
		FRTParticle& P = Spawn(Smoke);
		const double A = I / 16.0 * UE_DOUBLE_TWO_PI;
		P.P = At + FVector(0, 0, 20);
		P.V = FVector(FMath::Cos(A) * 500, FMath::Sin(A) * 500, 30);
		P.Life = P.MaxLife = 1.4;
		P.Size = 1.4;
		P.Grow = 1.6;
		P.Drag = 2;
		P.Alpha = 0.4;
		P.From = P.To = FLinearColor(0.85f, 0.88f, 0.86f);
	}
	Flash(At, 4000);
}

void ARTEffects::Muzzle(const FVector& At, const FVector& Dir, double GroundZ)
{
	if (ARTAudio* Audio = ARTAudio::Get(this)) Audio->Play(ERTSound::Shot, At);
	Flash(At, 30000);
	for (int32 I = 0; I < 6; ++I)
	{
		FRTParticle& P = Spawn(Fire);
		const double S = Rand(100, 800);
		P.P = At + Dir * S * 0.15;
		P.V = Dir * S;
		P.Life = P.MaxLife = Rand(0.06, 0.11);
		P.Size = Rand(0.5, 1.1);
		P.From = P.To = FLinearColor(3, 1.8f, 0.8f);
	}
	// пороховой дым кольцом вокруг дульного тормоза
	const FVector Side = FVector::CrossProduct(Dir, FVector::UpVector).GetSafeNormal();
	for (int32 I = 0; I < 10; ++I)
	{
		FRTParticle& P = Spawn(Smoke);
		const double A = I / 10.0 * UE_DOUBLE_TWO_PI;
		P.P = At;
		P.V = Side * FMath::Cos(A) * 400 + FVector(0, 0, FMath::Sin(A) * 300 + 50) + Dir * 300;
		P.Life = P.MaxLife = Rand(1.6, 2.6);
		P.Size = Rand(0.6, 1.0);
		P.Grow = 1.8;
		P.Drag = 1.6;
		P.Alpha = 0.3;
		P.From = P.To = FLinearColor(0.4f, 0.38f, 0.35f);
	}
	// пыль от ударной волны, если ствол низко над землёй
	if (At.Z - GroundZ < 300)
	{
		for (int32 I = 0; I < 12; ++I)
		{
			FRTParticle& P = Spawn(Smoke);
			const double A = FMath::FRand() * UE_DOUBLE_TWO_PI;
			P.P = FVector(At.X, At.Y, GroundZ + 40);
			P.V = FVector(FMath::Cos(A) * 600, FMath::Sin(A) * 600, 60);
			P.Life = P.MaxLife = 1.8;
			P.Size = 1.6;
			P.Grow = 2;
			P.Drag = 2;
			P.Alpha = 0.25;
			P.From = P.To = FLinearColor(0.32f, 0.28f, 0.21f);
		}
	}
}

void ARTEffects::Tracer(const FVector& At)
{
	FRTParticle& P = Spawn(Fire);
	P.P = At;
	P.Life = P.MaxLife = 0.12;
	P.Size = 0.35;
	P.From = P.To = FLinearColor(3, 1.8f, 0.7f);
}

void ARTEffects::Exhaust(const FVector& At, double Power)
{
	FRTParticle& P = Spawn(Smoke);
	P.P = At;
	P.V = FVector(Rand(-30, 30), Rand(-30, 30), 100 + Power * 100);
	P.Life = P.MaxLife = Rand(0.8, 1.4);
	P.Size = 0.25;
	P.Grow = 1.8;
	P.Drag = 1;
	P.Alpha = 0.04 + Power * 0.12;
	P.From = P.To = FLinearColor(0.16f, 0.16f, 0.15f);
}

void ARTEffects::Dust(const FVector& At, double Power)
{
	FRTParticle& P = Spawn(Smoke);
	P.P = At + FVector(Rand(-80, 80), Rand(-80, 80), 30);
	P.V = FVector(Rand(-80, 80), Rand(-80, 80), Rand(40, 120));
	P.Life = P.MaxLife = Rand(1.2, 2.2);
	P.Size = 0.8;
	P.Grow = 1.6;
	P.Drag = 1.2;
	P.Alpha = 0.2 * Power;
	P.From = P.To = FLinearColor(0.36f, 0.31f, 0.23f);
}

void ARTEffects::Wake(const FVector& At)
{
	FRTParticle& P = Spawn(Smoke);
	P.P = At + FVector(Rand(-50, 50), Rand(-50, 50), 10);
	P.V = FVector(Rand(-100, 100), Rand(-100, 100), Rand(50, 150));
	P.Life = P.MaxLife = Rand(0.7, 1.1);
	P.Size = 0.8;
	P.Grow = 1.6;
	P.Gravity = 3;
	P.Drag = 1;
	P.Alpha = 0.4;
	P.From = P.To = FLinearColor(0.85f, 0.88f, 0.86f);
}

void ARTEffects::Burn(const FVector& At)
{
	FRTParticle& F = Spawn(Fire);
	F.P = At + FVector(Rand(-80, 80), Rand(-80, 80), Rand(0, 60));
	F.V = FVector(0, 0, Rand(150, 300));
	F.Life = F.MaxLife = Rand(0.4, 0.8);
	F.Size = Rand(1.1, 2);
	F.Grow = 0.5;
	F.From = FLinearColor(3, 1.4f, 0.4f);
	F.To = FLinearColor(0.5f, 0.1f, 0.02f);

	if (FMath::FRand() > 0.35) return; // дым реже огня, иначе столб закрывает пол-экрана
	FRTParticle& S = Spawn(Smoke);
	S.P = At + FVector(Rand(-50, 50), Rand(-50, 50), 100);
	S.V = FVector(Rand(-40, 40) + 60, Rand(-40, 40), Rand(250, 400));
	S.Life = S.MaxLife = Rand(3, 5);
	S.Size = 1.2;
	S.Grow = 1.8;
	S.Drag = 0.4;
	S.Alpha = 0.4;
	S.From = FLinearColor(0.03f, 0.03f, 0.03f);
	S.To = FLinearColor(0.2f, 0.2f, 0.2f);
}

void ARTEffects::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (LightT.Num() != Lights.Num())
	{
		LightT.Init(0, Lights.Num());
		LightPeak.Init(0, Lights.Num());
	}
	const float Dt = FMath::Min(DeltaSeconds, 0.05f);
	UpdatePool(Smoke, Dt);
	UpdatePool(Fire, Dt);
	UpdatePool(Debris, Dt);
	for (int32 I = 0; I < Lights.Num(); ++I)
	{
		LightT[I] = FMath::Max(0.0, LightT[I] - Dt);
		Lights[I]->SetIntensity(LightPeak[I] * FMath::Square(LightT[I] / 0.18));
	}
}
