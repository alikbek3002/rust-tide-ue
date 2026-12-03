#include "RTMatch.h"
#include "RTBot.h"
#include "RTTide.h"
#include "RTIsland.h"
#include "RTWorld.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "Kismet/GameplayStatics.h"
#include "EngineUtils.h"

#define LOCTEXT_NAMESPACE "RustTide"

/*
 * Карта боя, метры (x — восток, z — юг; высоты по RT::GroundHeight):
 *   база игрока  (0, 60)      0,52 м — южная улица, носом на север; канал рядом на x ≈ 23
 *   база врагов  (−36, −50)   1,47 м — у западного подножия северного холма, носом на юг
 *   A «Холм»     (−56, 8)     7,41 м — западный холм, сухо даже в шторм (4,6 м + волна до 1,2 м)
 *   B «Улица»    (−8, −22)    0,69 м — перекрёсток; в прилив (2,4 м) под водой на 1,7 м
 *   C «Причал»   (11,9, 26)   0,50 м — западный берег канала у пирса; край круга заходит в канал
 * «Гарпуны» стартуют в канале напротив своих баз: (24,7, 48) и (11,1, −46), там −4,2 м.
 */

namespace
{
	constexpr double BeaconRadius = 10;     // м, круг захвата
	constexpr double ClearRadiusBase = 14;  // м, вокруг базы не строим
	constexpr double ClearRadiusBeacon = 12;
	constexpr double CaptureRate = 1.0 / 6; // доля шкалы в секунду на одну машину
	constexpr double EnemyCaptureK = 1.0;   // враги захватывают медленнее: фора игроку
	constexpr int32 MaxCounted = 2;         // больше двух машин захват не ускоряют
	constexpr double DecayRate = 1.0 / 20;  // пустой маяк медленно возвращается к хозяину
	constexpr double FloodDepth = 1.0;      // глубже — маяк «под водой», берут только с воды
	constexpr double HighTideLevel = 2.4;   // уровень прилива из ARTTide
	constexpr double MastHeight = 9;        // м: торчит над штормом

	TArray<FRTBeacon> MakeBeacons()
	{
		auto Make = [](const FText& Name, double X, double Z)
		{
			FRTBeacon B;
			B.Name = Name;
			B.X = X;
			B.Z = Z;
			B.Radius = BeaconRadius;
			// Низина: в прилив вода над ней глубже метра
			B.bLowGround = RT::GroundHeight(X, Z) < HighTideLevel - FloodDepth;
			return B;
		};
		TArray<FRTBeacon> Out;
		Out.Add(Make(LOCTEXT("BeaconHill", "Холм"), -56, 8));
		Out.Add(Make(LOCTEXT("BeaconStreet", "Улица"), -8, -22));
		Out.Add(Make(LOCTEXT("BeaconPier", "Причал"), RT::ChannelX(26) - 12, 26));
		return Out;
	}

	/** Куда «Бульдозер» возрождается, если база залита: западный холм, северный холм, западный склон. */
	const FVector2D DryRefuges[] = { FVector2D(-56, 8), FVector2D(-12, -64), FVector2D(-62, 22) };

	double MoveToward(double Cur, double Target, double Step)
	{
		return Cur < Target ? FMath::Min(Cur + Step, Target) : FMath::Max(Cur - Step, Target);
	}

	UStaticMesh* MatchShape(const TCHAR* Name)
	{
		return LoadObject<UStaticMesh>(nullptr, *FString::Printf(TEXT("/Engine/BasicShapes/%s.%s"), Name, Name));
	}

	UMaterialInterface* MatchMat(const TCHAR* Name)
	{
		return LoadObject<UMaterialInterface>(nullptr, *FString::Printf(TEXT("/Game/RustTide/Materials/%s.%s"), Name, Name));
	}
}

ARTMatch::ARTMatch()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PrePhysics;
	RootComponent = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	Beacons = MakeBeacons();
}

ARTMatch* ARTMatch::Get(const UObject* WorldContext)
{
	UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	if (!World) return nullptr;
	TActorIterator<ARTMatch> It(World);
	return It ? *It : nullptr;
}

double ARTMatch::BaseX(int32 InTeam) { return InTeam == 0 ? 0.0 : -36.0; }
double ARTMatch::BaseZ(int32 InTeam) { return InTeam == 0 ? 60.0 : -50.0; }
double ARTMatch::BaseHeading(int32 InTeam) { return InTeam == 0 ? -90.0 : 90.0; }

void ARTMatch::Clearings(TArray<FRTClearing>& Out)
{
	for (int32 K = 0; K < 2; ++K)
	{
		Out.Add({ BaseX(K), BaseZ(K), ClearRadiusBase });
	}
	for (const FRTBeacon& B : MakeBeacons())
	{
		Out.Add({ B.X, B.Z, ClearRadiusBeacon });
	}
}

ARTKrab* ARTMatch::Player() const
{
	return Cast<ARTKrab>(UGameplayStatics::GetPlayerPawn(this, 0));
}

void ARTMatch::BeginPlay()
{
	Super::BeginPlay();
	BuildBeacons();
	BuildCrates();
}

// ---------------------------------------------------------------- маяки: модель

void ARTMatch::BuildBeacons()
{
	UStaticMesh* Cyl = MatchShape(TEXT("Cylinder"));
	UStaticMesh* Cube = MatchShape(TEXT("Cube"));
	UStaticMesh* Sphere = MatchShape(TEXT("Sphere"));
	UMaterialInterface* Rust = MatchMat(TEXT("MI_RT_Rust"));
	UMaterialInterface* Pole = MatchMat(TEXT("MI_RT_Roof"));
	// Порядок как у BeaconLook: ничей — белый свет, игрок — зелёный, враги — красный, захват — мигает трассером
	LookMats = { MatchMat(TEXT("MI_Krab_Glass")), MatchMat(TEXT("MI_Krab_Armor")), MatchMat(TEXT("MI_RT_Flag")), MatchMat(TEXT("MI_RT_Tracer")) };

	// Фигуры из /Engine/BasicShapes — 1 м с центром посередине; точка и размеры в метрах
	auto Put = [this](UStaticMesh* Mesh, double X, double Y, double Z, const FVector& Size, UMaterialInterface* M) -> UStaticMeshComponent*
	{
		if (!Mesh) return nullptr;
		UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(this);
		C->SetMobility(EComponentMobility::Movable);
		C->SetStaticMesh(Mesh);
		C->SetupAttachment(RootComponent);
		C->SetWorldLocation(RT::ToUE(X, Y, Z));
		C->SetWorldScale3D(Size);
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->SetGenerateOverlapEvents(false);
		if (M)
		{
			for (int32 I = 0; I < C->GetNumMaterials(); ++I) C->SetMaterial(I, M);
		}
		C->RegisterComponent();
		return C;
	};

	BeaconMeshes.Reset();
	for (const FRTBeacon& B : Beacons)
	{
		const double G = RT::GroundHeight(B.X, B.Z);
		// Тумба, мачта 9 м (над штормовой водой +4,6 м), фонарь-шар на макушке и флаг сбоку
		Put(Cyl, B.X, G + 0.2, B.Z, FVector(2.4, 2.4, 0.8), Rust);
		Put(Cyl, B.X, G + MastHeight / 2, B.Z, FVector(0.22, 0.22, MastHeight), Pole);
		UStaticMeshComponent* Lamp = Put(Sphere, B.X, G + MastHeight + 0.5, B.Z, FVector(1.2), LookMats[0]);
		UStaticMeshComponent* Flag = Put(Cube, B.X, G + MastHeight - 1.0, B.Z + 0.9, FVector(0.05, 1.6, 1.0), LookMats[0]);
		BeaconMeshes.Add(Lamp);
		BeaconMeshes.Add(Flag);

		// Столбики по кругу захвата: видно, докуда надо доехать. Те, что в канале, уходят под воду
		for (int32 K = 0; K < 8; ++K)
		{
			const double A = K / 8.0 * UE_DOUBLE_TWO_PI;
			const double Px = B.X + FMath::Cos(A) * B.Radius;
			const double Pz = B.Z + FMath::Sin(A) * B.Radius;
			Put(Cube, Px, RT::GroundHeight(Px, Pz) + 0.5, Pz, FVector(0.3, 0.3, 1.4), Rust);
		}
	}
	BeaconLook.Init(-1, Beacons.Num());
}

void ARTMatch::UpdateBeaconVisuals(double Dt)
{
	if (LookMats.Num() < 4) return;
	BlinkT += Dt;
	const bool bBlinkOn = FMath::Fmod(BlinkT, 0.8) < 0.4;
	for (int32 I = 0; I < Beacons.Num() && I < BeaconLook.Num(); ++I)
	{
		const FRTBeacon& B = Beacons[I];
		int32 Look = B.Owner < 0 ? 0 : B.Owner == 0 ? 1 : 2;
		// Шкала ушла от значения хозяина — маяк захватывают, фонарь мигает
		const double Settled = B.Owner < 0 ? 0.0 : B.Owner == 0 ? 1.0 : -1.0;
		if (State == ERTMatchState::Playing && FMath::Abs(B.Capture - Settled) > 0.05 && bBlinkOn) Look = 3;
		if (BeaconLook[I] == Look) continue;
		BeaconLook[I] = Look;
		for (int32 K = 0; K < 2; ++K)
		{
			const int32 Index = I * 2 + K;
			UStaticMeshComponent* C = BeaconMeshes.IsValidIndex(Index) ? BeaconMeshes[Index].Get() : nullptr;
			if (!C) continue;
			for (int32 M = 0; M < C->GetNumMaterials(); ++M) C->SetMaterial(M, LookMats[Look]);
		}
	}
}

// ---------------------------------------------------------------- маяки: захват и очки

void ARTMatch::UpdateBeacons(double Dt)
{
	ARTTide* Tide = ARTTide::Get(this);
	const double Water = Tide ? Tide->Level() : 0.0;
	for (FRTBeacon& B : Beacons)
	{
		B.bFlooded = B.bLowGround && Water - RT::GroundHeight(B.X, B.Z) > FloodDepth;

		// Кто стоит в круге
		int32 Count[2] = { 0, 0 };
		for (ARTKrab* V : AllVehicles)
		{
			if (!V || !V->bAlive) continue;
			const FVector P = V->PosRT();
			if (FMath::Square(P.X - B.X) + FMath::Square(P.Z - B.Z) > B.Radius * B.Radius) continue;
			// Маяк под водой: считаются только те, кто держится на плаву
			if (B.bFlooded && V->State != ERTTankState::Float && V->Type != ERTVehicleType::Harpoon) continue;
			Count[V->Team == 0 ? 0 : 1]++;
		}
		const int32 Mine = FMath::Min(Count[0], MaxCounted);
		const int32 Theirs = FMath::Min(Count[1], MaxCounted);

		// Одна команда — шкала ползёт к ней; обе — спорный, стоит; никого — медленно к хозяину
		if (Mine > 0 && Theirs == 0) B.Capture = FMath::Min(1.0, B.Capture + Mine * CaptureRate * Dt);
		else if (Theirs > 0 && Mine == 0) B.Capture = FMath::Max(-1.0, B.Capture - Theirs * CaptureRate * EnemyCaptureK * Dt);
		else if (Mine == 0 && Theirs == 0)
		{
			const double Rest = B.Owner < 0 ? 0.0 : B.Owner == 0 ? 1.0 : -1.0;
			B.Capture = MoveToward(B.Capture, Rest, DecayRate * Dt);
		}

		// Шкала дошла до края — маяк меняет хозяина
		if (B.Capture >= 1 && B.Owner != 0)
		{
			B.Owner = 0;
			BeaconsCaptured++;
			OnEvent.Broadcast(FText::Format(LOCTEXT("BeaconOurs", "Маяк «{0}» наш"), B.Name), true);
		}
		else if (B.Capture <= -1 && B.Owner != 1)
		{
			B.Owner = 1;
			OnEvent.Broadcast(FText::Format(LOCTEXT("BeaconTheirs", "Враги захватили маяк «{0}»"), B.Name), false);
		}

		// Каждый свой маяк — очко в секунду
		if (B.Owner >= 0) Score[B.Owner] += Dt;
	}
}

// ---------------------------------------------------------------- машины

FVector ARTMatch::SpawnPoint(const ARTKrab* V, int32 Slot) const
{
	const int32 T = V->Team == 0 ? 0 : 1;
	const double Heading = BaseHeading(T);

	// Катер — в канал напротив своей базы: там 4,2 м даже в отлив. Каждый следующий — на 6 м дальше от центра
	if (V->Type == ERTVehicleType::Harpoon)
	{
		const double Z = T == 0 ? 48.0 + Slot * 6.0 : -46.0 - Slot * 6.0;
		return FVector(RT::ChannelX(Z), Z, Heading);
	}

	// Танки — на базе, рядком через 8 м
	static const double SlotOffset[3] = { 0, -8, 8 };
	const double Off = SlotOffset[FMath::Clamp(Slot, 0, 2)];
	double X = BaseX(T) + Off;
	double Z = BaseZ(T);

	// «Бульдозер» на залитой базе сразу заглохнет — ставим его на ближайшую сухую высоту
	const ARTTide* Tide = ARTTide::Get(this);
	const double Water = Tide ? Tide->Level() : 0.0;
	if (V->Type == ERTVehicleType::Bulldozer && Water - RT::GroundHeight(X, Z) > 0.5)
	{
		double BestD = 1e9;
		for (const FVector2D& R : DryRefuges)
		{
			if (RT::GroundHeight(R.X, R.Y) - Water < 1.2) continue;
			const double D = FVector2D::Distance(R, FVector2D(BaseX(T), BaseZ(T)));
			if (D < BestD)
			{
				BestD = D;
				X = R.X + Off * 0.5;
				Z = R.Y;
			}
		}
	}
	return FVector(X, Z, Heading);
}

ARTKrab* ARTMatch::SpawnVehicle(ERTVehicleType InType, int32 InTeam, int32 Slot)
{
	UWorld* World = GetWorld();
	if (!World) return nullptr;

	// Паспорт и модель — до BeginPlay: SpawnActorDeferred → InitVehicle → FinishSpawning
	const FTransform Xf(FRotator(0, BaseHeading(InTeam), 0), RT::ToUE(BaseX(InTeam), RT::GroundHeight(BaseX(InTeam), BaseZ(InTeam)), BaseZ(InTeam)));
	ARTKrab* V = World->SpawnActorDeferred<ARTKrab>(ARTKrab::StaticClass(), Xf, nullptr, nullptr, ESpawnActorCollisionHandlingMethod::AlwaysSpawn);
	if (!V) return nullptr;
	V->InitVehicle(InType, InTeam);
	V->FinishSpawning(Xf);

	Slots.Add(TWeakObjectPtr<ARTKrab>(V), Slot);
	const FVector S = SpawnPoint(V, Slot);
	V->Respawn(S.X, S.Y, S.Z);
	V->OnDied.AddUObject(this, &ARTMatch::HandleDeath);
	AllVehicles.Add(V);

	FActorSpawnParameters P;
	P.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	if (ARTBot* Bot = World->SpawnActor<ARTBot>(P))
	{
		Bot->Setup(V, this);
		Bots.Add(Bot);
	}
	return V;
}

void ARTMatch::SpawnBots()
{
	// 4 на 3: игрок + «Бульдозер», «Гарпун» и «Краб» против «Краба», «Бульдозера» и «Гарпуна». Слот 0 у своих занят игроком.
	// Третий союзный бот — фора: пока новичок разбирается с управлением, команда не проигрывает всухую
	SpawnVehicle(ERTVehicleType::Bulldozer, 0, 1);
	SpawnVehicle(ERTVehicleType::Harpoon, 0, 2);
	SpawnVehicle(ERTVehicleType::Crab, 0, 2); // танки и катера стоят в разных местах, слот 2 у танков свободен
	SpawnVehicle(ERTVehicleType::Crab, 1, 0);
	SpawnVehicle(ERTVehicleType::Bulldozer, 1, 1);
	SpawnVehicle(ERTVehicleType::Harpoon, 1, 2);
}

void ARTMatch::ClearBots()
{
	ARTKrab* P = Player();
	for (ARTBot* Bot : Bots)
	{
		if (Bot) Bot->Destroy();
	}
	Bots.Reset();
	for (ARTKrab* V : AllVehicles)
	{
		if (V && V != P) V->Destroy();
	}
	AllVehicles.Reset();
}

void ARTMatch::HandleDeath(ARTKrab* Victim, ARTKrab* Killer)
{
	if (State != ERTMatchState::Playing || !Victim) return;
	RespawnTimers.Add(TWeakObjectPtr<ARTKrab>(Victim), Victim->Team == 1 ? EnemyRespawnDelay : RespawnDelay);
	// Подбитый враг — очки команде: бой важен сам по себе, а не только стояние на маяках
	if (Killer && Killer->Team != Victim->Team) Score[Killer->Team == 0 ? 0 : 1] += KillPoints;
	ARTKrab* P = Player();
	if (Victim == P)
	{
		Deaths++;
		PlayerRespawnIn = RespawnDelay;
		OnEvent.Broadcast(LOCTEXT("PlayerDown", "Нас подбили · снова в бой через 6 с"), false);
	}
	else if (Victim->Team != 0)
	{
		if (Killer && Killer == P)
		{
			Kills++;
			OnEvent.Broadcast(FText::Format(LOCTEXT("EnemyKilled", "Враг уничтожен: {0}"), Victim->Spec().Name), true);
		}
		else
		{
			OnEvent.Broadcast(FText::Format(LOCTEXT("EnemyKilledAlly", "Союзники подбили: {0}"), Victim->Spec().Name), true);
		}
	}
	else
	{
		OnEvent.Broadcast(FText::Format(LOCTEXT("AllyLost", "Подбит союзник: {0}"), Victim->Spec().Name), false);
	}
}

// ---------------------------------------------------------------- груз

void ARTMatch::BuildCrates()
{
	UStaticMesh* Cube = MatchShape(TEXT("Cube"));
	UStaticMesh* Cyl = MatchShape(TEXT("Cylinder"));
	UMaterialInterface* Box = MatchMat(TEXT("MI_RT_Container_0"));
	UMaterialInterface* Glow = MatchMat(TEXT("MI_RT_Tracer"));
	Crates.SetNum(CratesPerPhase);
	CrateMeshes.Reset();
	for (int32 I = 0; I < CratesPerPhase; ++I)
	{
		for (int32 Part = 0; Part < 2; ++Part)
		{
			UStaticMeshComponent* M = NewObject<UStaticMeshComponent>(this);
			M->SetMobility(EComponentMobility::Movable);
			M->SetStaticMesh(Part == 0 ? Cube : Cyl);
			M->SetupAttachment(RootComponent);
			// Короб 1,8 × 1,8 × 1,3 м и тонкий светящийся шест 7 м: его видно издалека и над водой
			M->SetWorldScale3D(Part == 0 ? FVector(1.8, 1.8, 1.3) : FVector(0.16, 0.16, 7.0));
			M->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			M->SetGenerateOverlapEvents(false);
			M->SetCastShadow(false);
			if (UMaterialInterface* Mat = Part == 0 ? Box : Glow) M->SetMaterial(0, Mat);
			M->SetVisibility(false);
			M->RegisterComponent();
			CrateMeshes.Add(M);
		}
	}
}

void ARTMatch::SpawnCrates(int32 Phase)
{
	CratePhase = Phase;
	const ARTIsland* Island = nullptr;
	TActorIterator<ARTIsland> IslandIt(GetWorld());
	if (IslandIt) Island = *IslandIt;

	// Отлив: сухие улицы. Прилив: затопленные улицы и канал. Шторм: любая глубокая вода между крышами
	const double MaxGround = Phase == 0 ? 1.6 : Phase == 1 ? 1.2 : 2.6;
	const double MinGround = Phase == 0 ? 0.3 : -10.0;
	int32 Placed = 0;
	for (FRTCrate& Cr : Crates) Cr.bActive = false;
	for (int32 Try = 0; Try < 400 && Placed < Crates.Num(); ++Try)
	{
		const double X = FMath::FRandRange(-75.0, 45.0);
		const double Z = FMath::FRandRange(-70.0, 70.0);
		const double G = RT::GroundHeight(X, Z);
		if (G > MaxGround || G < MinGround) continue;
		// Не у баз (иначе ящик достаётся даром) и не кучей
		bool bOk = true;
		for (int32 T = 0; T < 2 && bOk; ++T) bOk = FMath::Square(X - BaseX(T)) + FMath::Square(Z - BaseZ(T)) > 30.0 * 30.0;
		for (int32 I = 0; I < Placed && bOk; ++I) bOk = FMath::Square(X - Crates[I].X) + FMath::Square(Z - Crates[I].Z) > 28.0 * 28.0;
		// Не внутри дома и не вплотную к стене
		if (bOk && Island)
		{
			static const double Off[5][2] = { { 0, 0 }, { 4, 0 }, { -4, 0 }, { 0, 4 }, { 0, -4 } };
			for (int32 K = 0; K < 5 && bOk; ++K) bOk = !RT::InsideCollider(X + Off[K][0], G + 0.5, Z + Off[K][1], Island->Colliders);
		}
		if (!bOk) continue;
		Crates[Placed].X = X;
		Crates[Placed].Z = Z;
		Crates[Placed].bActive = true;
		++Placed;
	}
	if (Placed > 0)
	{
		const FText Where = Phase == 0 ? LOCTEXT("CratesEbb", "Груз на сухих улицах: {0} ящика")
			: Phase == 1 ? LOCTEXT("CratesTide", "Груз всплыл на затопленных улицах: {0} ящика")
			: LOCTEXT("CratesStorm", "Шторм разнёс груз по воде: {0} ящика");
		OnEvent.Broadcast(FText::Format(Where, FText::AsNumber(Placed)), true);
	}
}

void ARTMatch::UpdateCrates(double Dt)
{
	ARTTide* Tide = ARTTide::Get(this);
	if (!Tide) return;
	if (Tide->PhaseIndex() != CratePhase) SpawnCrates(Tide->PhaseIndex());

	ARTKrab* P = Player();
	const double Spin = GetWorld()->GetTimeSeconds();
	for (int32 I = 0; I < Crates.Num(); ++I)
	{
		FRTCrate& Cr = Crates[I];
		// Кто подъехал вплотную — забрал
		if (Cr.bActive)
		{
			for (ARTKrab* V : AllVehicles)
			{
				if (!V || !V->bAlive) continue;
				const FVector Pos = V->PosRT();
				if (FMath::Square(Pos.X - Cr.X) + FMath::Square(Pos.Z - Cr.Z) > 5.0 * 5.0) continue;
				Cr.bActive = false;
				const int32 T = V->Team == 0 ? 0 : 1;
				Score[T] += CratePoints;
				if (V == P)
				{
					CratesTaken++;
					OnEvent.Broadcast(LOCTEXT("CrateMine", "Груз наш: +25 очков команде"), true);
				}
				else OnEvent.Broadcast(T == 0 ? LOCTEXT("CrateOurs", "Союзники забрали груз") : LOCTEXT("CrateTheirs", "Враги забрали груз"), T == 0);
				break;
			}
		}

		// Ящик стоит на земле или качается на воде
		const double Y = FMath::Max(RT::GroundHeight(Cr.X, Cr.Z), Tide->WaterY(Cr.X, Cr.Z)) + 0.55 + 0.12 * FMath::Sin(Spin * 1.7 + I);
		for (int32 Part = 0; Part < 2; ++Part)
		{
			UStaticMeshComponent* M = CrateMeshes.IsValidIndex(I * 2 + Part) ? CrateMeshes[I * 2 + Part].Get() : nullptr;
			if (!M) continue;
			if (M->IsVisible() != Cr.bActive) M->SetVisibility(Cr.bActive);
			if (!Cr.bActive) continue;
			M->SetWorldLocationAndRotation(RT::ToUE(Cr.X, Y + (Part == 0 ? 0.0 : 4.0), Cr.Z), FRotator(0, Part == 0 ? Spin * 25.0 : 0.0, 0));
		}
	}
}

void ARTMatch::UpdateTows(double Dt)
{
	const ARTTide* Tide = ARTTide::Get(this);
	const double Water = Tide ? Tide->Level() : 0.0;
	for (ARTKrab* V : AllVehicles)
	{
		if (!V || !V->bAlive || V->State != ERTTankState::Stalled)
		{
			if (V) V->StalledFor = 0;
			continue;
		}
		V->StalledFor += Dt;
		if (V->StalledFor < TowDelay) continue;

		// Ближайшая высота, которая останется сухой с запасом
		const FVector P = V->PosRT();
		double BestD = 1e9, Bx = P.X, Bz = P.Z;
		bool bFound = false;
		for (const FVector2D& R : DryRefuges)
		{
			if (RT::GroundHeight(R.X, R.Y) - Water < 1.2) continue;
			const double D = FVector2D::Distance(R, FVector2D(P.X, P.Z));
			if (D < BestD) { BestD = D; Bx = R.X; Bz = R.Y; bFound = true; }
		}
		if (bFound) V->Tow(Bx + (V->Team == 0 ? 4.0 : -4.0), Bz);
		else V->StalledFor = 0;
	}
}

void ARTMatch::UpdateRespawns(double Dt)
{
	TArray<TWeakObjectPtr<ARTKrab>> Ready;
	for (auto& Pair : RespawnTimers)
	{
		Pair.Value -= Dt;
		if (Pair.Value <= 0) Ready.Add(Pair.Key);
	}
	ARTKrab* P = Player();
	const double* Left = P ? RespawnTimers.Find(TWeakObjectPtr<ARTKrab>(P)) : nullptr;
	PlayerRespawnIn = Left ? FMath::Max(0.0, *Left) : 0.0;

	for (const TWeakObjectPtr<ARTKrab>& Weak : Ready)
	{
		RespawnTimers.Remove(Weak);
		ARTKrab* V = Weak.Get();
		if (!V) continue;
		const int32* Slot = Slots.Find(Weak);
		const FVector S = SpawnPoint(V, Slot ? *Slot : 0);
		V->Respawn(S.X, S.Y, S.Z);
		if (V == P)
		{
			PlayerRespawnIn = 0;
			OnEvent.Broadcast(LOCTEXT("PlayerBack", "Снова в бою"), true);
		}
	}
}

// ---------------------------------------------------------------- ход боя

void ARTMatch::ResetMatch()
{
	for (UStaticMeshComponent* M : CrateMeshes)
	{
		if (M) M->SetVisibility(false);
	}
	TimeLeft = MatchLength;
	Score[0] = Score[1] = 0;
	Winner = -1;
	Kills = Deaths = BeaconsCaptured = ScrapEarned = CratesTaken = 0;
	CratePhase = -1;
	for (FRTCrate& Cr : Crates) Cr.bActive = false;
	PlayerRespawnIn = 0;
	RespawnTimers.Empty();
	Slots.Empty();
	for (FRTBeacon& B : Beacons)
	{
		B.Owner = -1;
		B.Capture = 0;
		B.bFlooded = false;
	}
}

void ARTMatch::ParkPlayer()
{
	ARTKrab* P = Player();
	if (!P) return;
	bPlayerParked = true;
	// На верфи: машина стоит на базе, ввод выключен
	P->OnDied.RemoveAll(this);
	P->bStarted = false;
	P->HpBonus = 1.0 + 0.2 * FMath::Clamp(PlayerArmorLevel, 0, 3);
	const FVector S = SpawnPoint(P, 0);
	P->Respawn(S.X, S.Y, S.Z);
	AllVehicles.Reset();
	AllVehicles.Add(P);
}

void ARTMatch::StartMatch(ERTVehicleType InPlayerType)
{
	ClearBots();
	ResetMatch();
	PlayerType = InPlayerType;

	if (ARTTide* Tide = ARTTide::Get(this))
	{
		// Цикл прилива с начала: вода уже спала после шторма, впереди весь отлив. 300 с боя = один полный цикл
		Tide->T = Tide->Transition;
		Tide->bRunning = true;
	}

	ARTKrab* P = Player();
	if (P)
	{
		P->bStarted = false; // иначе Start() решит, что бой уже идёт
		P->HpBonus = 1.0 + 0.2 * FMath::Clamp(PlayerArmorLevel, 0, 3); // броня с верфи: +20 % за уровень
		P->InitVehicle(PlayerType, 0);
		Slots.Add(TWeakObjectPtr<ARTKrab>(P), 0);
		const FVector S = SpawnPoint(P, 0);
		P->Respawn(S.X, S.Y, S.Z);
		P->OnDied.RemoveAll(this);
		P->OnDied.AddUObject(this, &ARTMatch::HandleDeath);
		AllVehicles.Add(P);
		bPlayerParked = true;
	}
	SpawnBots();

	State = ERTMatchState::Playing;
	if (P) P->Start();
	OnStateChanged.Broadcast(State);
	OnEvent.Broadcast(LOCTEXT("MatchGo2", "В бой! Маяки, груз и подбитые враги дают очки"), true);
}

void ARTMatch::Finish()
{
	TimeLeft = FMath::Max(0.0, TimeLeft);
	Winner = Score[0] > Score[1] ? 0 : Score[1] > Score[0] ? 1 : -1;
	ScrapEarned = FMath::RoundToInt(Score[0] * 0.3) + Kills * 25 + BeaconsCaptured * 15 + CratesTaken * 30 + (Winner == 0 ? 100 : 20);
	PlayerRespawnIn = 0;
	RespawnTimers.Empty();
	State = ERTMatchState::Finished;

	// Все стоят: боты сами бросают управление вне боя, игроку выключаем ввод
	for (ARTKrab* V : AllVehicles)
	{
		if (!V) continue;
		V->Control.Throttle = 0;
		V->Control.Steer = 0;
		V->Control.bFire = false;
	}
	if (ARTKrab* P = Player())
	{
		P->bStarted = false;
		P->SetView(ERTView::Third);
	}
	if (ARTTide* Tide = ARTTide::Get(this)) Tide->bRunning = false;

	const FText Result = Winner == 0 ? LOCTEXT("Victory", "Победа") : Winner == 1 ? LOCTEXT("Defeat", "Поражение") : LOCTEXT("Draw", "Ничья");
	OnEvent.Broadcast(Result, Winner == 0);
	OnStateChanged.Broadcast(State);
}

void ARTMatch::ReturnToShipyard()
{
	ClearBots();
	ResetMatch();
	State = ERTMatchState::Shipyard;
	if (ARTTide* Tide = ARTTide::Get(this))
	{
		// На верфи вода стоит: отлив
		Tide->bRunning = false;
		Tide->T = Tide->Transition;
	}
	ParkPlayer();
	OnStateChanged.Broadcast(State);
}

// ---------------------------------------------------------------- кадр

void ARTMatch::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	const double Dt = FMath::Min((double)DeltaSeconds, 0.1);

	// Пешка игрока появляется позже матча — ставим её на базу в первом же кадре
	if (State == ERTMatchState::Shipyard && !bPlayerParked) ParkPlayer();

	if (State == ERTMatchState::Playing)
	{
		TimeLeft = FMath::Max(0.0, TimeLeft - Dt);
		UpdateBeacons(Dt);
		UpdateRespawns(Dt);
		UpdateTows(Dt);
		UpdateCrates(Dt);
		if (TimeLeft <= 0 || Score[0] >= ScoreToWin || Score[1] >= ScoreToWin) Finish();
	}
	UpdateBeaconVisuals(Dt);
}

#undef LOCTEXT_NAMESPACE
