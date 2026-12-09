#include "RTMatch.h"
#include "RTBot.h"
#include "RTTide.h"
#include "RTIsland.h"
#include "RTWorld.h"
#include "RTCampaign.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "Kismet/GameplayStatics.h"
#include "EngineUtils.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Net/UnrealNetwork.h"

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
	Crates.SetNum(CratesPerPhase);
	// Сеть: бой считает сервер, остальные получают снимок (Net) и события (MulticastSay)
	bReplicates = true;
	bAlwaysRelevant = true;
	SetNetUpdateFrequency(10.f);
	bAutoStart = FParse::Param(FCommandLine::Get(), TEXT("RTAutoStart"));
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
	// Машина игрока этого устройства. По сети у каждого телефона она своя
	return ARTKrab::Local(this);
}

// ---------------------------------------------------------------- сеть

void ARTMatch::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ARTMatch, Net);
}

void ARTMatch::PushNet()
{
	Net.State = (uint8)State;
	Net.TimeLeft = (float)TimeLeft;
	Net.Score0 = (float)Score[0];
	Net.Score1 = (float)Score[1];
	Net.Winner = (int8)Winner;
	Net.BeaconOwner.SetNum(Beacons.Num());
	Net.BeaconCapture.SetNum(Beacons.Num());
	for (int32 I = 0; I < Beacons.Num(); ++I)
	{
		Net.BeaconOwner[I] = (int8)Beacons[I].Owner;
		Net.BeaconCapture[I] = (float)Beacons[I].Capture;
	}
	Net.CratePos.SetNum(Crates.Num());
	uint8 Mask = 0;
	for (int32 I = 0; I < Crates.Num(); ++I)
	{
		Net.CratePos[I] = FVector2D(Crates[I].X, Crates[I].Z);
		if (Crates[I].bActive && I < 8) Mask |= (uint8)(1 << I);
	}
	Net.CrateMask = Mask;
}

void ARTMatch::PullNet()
{
	const ERTMatchState Old = State;
	State = (ERTMatchState)FMath::Clamp((int32)Net.State, 0, 2);
	TimeLeft = Net.TimeLeft;
	Score[0] = Net.Score0;
	Score[1] = Net.Score1;
	Winner = Net.Winner;
	for (int32 I = 0; I < Beacons.Num() && I < Net.BeaconOwner.Num() && I < Net.BeaconCapture.Num(); ++I)
	{
		Beacons[I].Owner = Net.BeaconOwner[I];
		Beacons[I].Capture = Net.BeaconCapture[I];
	}
	for (int32 I = 0; I < Crates.Num() && I < Net.CratePos.Num(); ++I)
	{
		Crates[I].X = Net.CratePos[I].X;
		Crates[I].Z = Net.CratePos[I].Y;
		Crates[I].bActive = (Net.CrateMask & (1 << I)) != 0;
	}
	if (State != Old)
	{
		UpdateLocalView();
		OnStateChanged.Broadcast(State);
	}
}

void ARTMatch::OnRep_Net()
{
	PullNet();
}

void ARTMatch::MulticastSay_Implementation(const FString& ForTeam0, bool bGood0, const FString& ForTeam1, bool bGood1, ARTKrab* Skip1, ARTKrab* Skip2)
{
	if (GetNetMode() == NM_DedicatedServer) return;
	const ARTKrab* L = ARTKrab::Local(this);
	if (L && (L == Skip1 || L == Skip2)) return;
	const bool bSecond = L && L->Team == 1;
	OnEvent.Broadcast(FText::FromString(bSecond ? ForTeam1 : ForTeam0), bSecond ? bGood1 : bGood0);
}

void ARTMatch::Say(const FText& ForTeam0, bool bGood0, const FText& ForTeam1, bool bGood1, ARTKrab* Skip1, ARTKrab* Skip2)
{
	MulticastSay(ForTeam0.ToString(), bGood0, ForTeam1.ToString(), bGood1, Skip1, Skip2);
}

void ARTMatch::SayTo(ARTKrab* V, const FText& Message, bool bGood)
{
	if (!V) return;
	if (V->bPlayerControlled) OnEvent.Broadcast(Message, bGood);
	else if (V->bHuman) V->ClientFeed(Message.ToString(), bGood);
}

void ARTMatch::Humans(TArray<ARTKrab*>& Out) const
{
	UWorld* World = GetWorld();
	if (!World) return;
	for (FConstPlayerControllerIterator It = World->GetPlayerControllerIterator(); It; ++It)
	{
		const APlayerController* PC = It->Get();
		if (ARTKrab* V = PC ? Cast<ARTKrab>(PC->GetPawn()) : nullptr) Out.Add(V);
	}
}

int32 ARTMatch::HumanCount() const
{
	int32 N = 0;
	for (TActorIterator<ARTKrab> It(GetWorld()); It; ++It) N += It->bHuman ? 1 : 0;
	return N;
}

int32 ARTMatch::TakeSlot(ERTVehicleType InType, int32 InTeam)
{
	return SlotCount[InTeam == 0 ? 0 : 1][InType == ERTVehicleType::Harpoon ? 1 : 0]++;
}

void ARTMatch::AdoptHumans()
{
	TArray<ARTKrab*> H;
	Humans(H);
	for (ARTKrab* V : H)
	{
		if (V->bAdopted) continue;
		// Новый игрок идёт в ту команду, где людей меньше: первый (хозяин игры) — в команду 0, второй — к противнику
		int32 N[2] = { 0, 0 };
		for (const ARTKrab* O : H)
		{
			if (O->bAdopted) N[O->Team == 0 ? 0 : 1]++;
		}
		const int32 T = N[1] < N[0] ? 1 : 0;
		V->bAdopted = true;
		V->HumanIndex = N[T];
		if (V->Team != T) V->InitVehicle(V->Type, T);
		if (State == ERTMatchState::Playing) EnterBattle(V);
		else Park(V);
		if (N[0] + N[1] > 0) SayAll(LOCTEXT("Joined", "К игре подключился ещё один игрок"), true);
	}
	bVersus = false;
	for (const ARTKrab* V : H)
	{
		if (V->bAdopted && V->Team == 1) bVersus = true;
	}
}

void ARTMatch::Park(ARTKrab* V)
{
	// На верфи: машина стоит на базе своей команды, ввод выключен
	V->OnDied.RemoveAll(this);
	if (V->bPlayerControlled) V->bStarted = false;
	const FVector S = SpawnPoint(V, V->HumanIndex);
	V->Respawn(S.X, S.Y, S.Z);
	AllVehicles.AddUnique(V);
}

void ARTMatch::EnterBattle(ARTKrab* V)
{
	const int32 T = V->Team == 0 ? 0 : 1;
	if (V->bPlayerControlled) V->bStarted = false; // иначе Start() решит, что бой уже идёт
	V->InitVehicle(V->WantType, T);                // броня с верфи уже в HpBonus (SetLoadout)
	V->StatKills = V->StatDeaths = V->StatBeacons = V->StatCrates = 0;
	V->RespawnIn = 0;
	const int32 Slot = TakeSlot(V->WantType, T);
	Slots.Add(TWeakObjectPtr<ARTKrab>(V), Slot);
	const FVector S = SpawnPoint(V, Slot);
	V->Respawn(S.X, S.Y, S.Z);
	V->OnDied.RemoveAll(this);
	V->OnDied.AddUObject(this, &ARTMatch::HandleDeath);
	AllVehicles.AddUnique(V);
}

void ARTMatch::UpdateLocalView()
{
	const ARTKrab* L = ARTKrab::Local(this);
	if (!L) return;
	Kills = L->StatKills;
	Deaths = L->StatDeaths;
	BeaconsCaptured = L->StatBeacons;
	CratesTaken = L->StatCrates;
	PlayerRespawnIn = L->RespawnIn;
	if (State == ERTMatchState::Finished)
	{
		const int32 My = L->Team == 1 ? 1 : 0;
		ScrapEarned = FMath::RoundToInt(Score[My] * 0.3) + Kills * 25 + BeaconsCaptured * 15 + CratesTaken * 30 + (Winner == My ? 100 : 20);
	}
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
	// «Наш» цвет — у команды игрока этого устройства
	const ARTKrab* Mine = ARTKrab::Local(this);
	const int32 My = Mine && Mine->Team == 1 ? 1 : 0;
	for (int32 I = 0; I < Beacons.Num() && I < BeaconLook.Num(); ++I)
	{
		const FRTBeacon& B = Beacons[I];
		int32 Look = B.Owner < 0 ? 0 : B.Owner == My ? 1 : 2;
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
		const int32 NewOwner = B.Capture >= 1 && B.Owner != 0 ? 0 : B.Capture <= -1 && B.Owner != 1 ? 1 : -1;
		if (NewOwner >= 0)
		{
			B.Owner = NewOwner;
			for (ARTKrab* V : AllVehicles)
			{
				if (V && V->bHuman && (V->Team == 0 ? 0 : 1) == NewOwner) V->StatBeacons++;
			}
			const FText OursText = FText::Format(LOCTEXT("BeaconOurs", "Маяк «{0}» наш"), B.Name);
			const FText TheirsText = FText::Format(LOCTEXT("BeaconTheirs", "Враги захватили маяк «{0}»"), B.Name);
			Say(NewOwner == 0 ? OursText : TheirsText, NewOwner == 0, NewOwner == 0 ? TheirsText : OursText, NewOwner == 1);
			Cue(NewOwner == 0 ? ERTCue::BeaconOurs : ERTCue::BeaconTheirs);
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
	static const double SlotOffset[4] = { 0, -8, 8, -16 };
	const double Off = SlotOffset[FMath::Clamp(Slot, 0, 3)];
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
	// Один игрок: 4 на 3 — игрок + «Бульдозер», «Гарпун» и «Краб» против «Краба», «Бульдозера» и «Гарпуна».
	// Третий союзный бот — фора: пока новичок разбирается с управлением, команда не проигрывает всухую.
	// По сети: люди в обеих командах, каждую добираем ботами до четырёх машин, форы нет
	int32 N[2] = { 0, 0 };
	for (const ARTKrab* V : AllVehicles)
	{
		if (V && V->bHuman) N[V->Team == 0 ? 0 : 1]++;
	}
	bVersus = N[1] > 0;
	static const ERTVehicleType Ally[3] = { ERTVehicleType::Bulldozer, ERTVehicleType::Harpoon, ERTVehicleType::Crab };
	static const ERTVehicleType Foe[3] = { ERTVehicleType::Crab, ERTVehicleType::Bulldozer, ERTVehicleType::Harpoon };
	const FRTMission* M = CurrentMission();
	for (int32 T = 0; T < 2; ++T)
	{
		const bool bSolo = T == 1 && N[1] == 0;
		int32 Count = bSolo ? 3 : FMath::Clamp(4 - N[T], 0, 3);
		// Кампания: число ботов задаёт бой (учебный — 1 союзник на 2 слабых врага, финал — 4 врага)
		if (M) Count = T == 0 ? FMath::Clamp(M->Allies, 0, 3) : FMath::Clamp(M->Foes, 1, 4);
		for (int32 I = 0; I < Count; ++I)
		{
			const ERTVehicleType BotType = T == 1 && N[1] == 0 ? Foe[I % 3] : Ally[I % 3];
			SpawnVehicle(BotType, T, TakeSlot(BotType, T));
		}
	}
}

void ARTMatch::ClearBots()
{
	for (ARTBot* Bot : Bots)
	{
		if (Bot) Bot->Destroy();
	}
	Bots.Reset();
	// Машины людей остаются: они одни на всю игру
	for (ARTKrab* V : AllVehicles)
	{
		if (IsValid(V) && !V->bHuman) V->Destroy();
	}
	AllVehicles.Reset();
}

void ARTMatch::HandleDeath(ARTKrab* Victim, ARTKrab* Killer)
{
	if (State != ERTMatchState::Playing || !Victim) return;
	const int32 Vt = Victim->Team == 0 ? 0 : 1;
	// Вражеские боты возвращаются в бой дольше — фора одиночному игроку. Люди и бой «люди против людей» — без форы
	const double Delay = Vt == 1 && !Victim->bHuman && !bVersus ? EnemyRespawnDelay : RespawnDelay;
	RespawnTimers.Add(TWeakObjectPtr<ARTKrab>(Victim), Delay);
	// Подбитый враг — очки команде: бой важен сам по себе, а не только стояние на маяках
	const bool bEnemyKill = Killer && Killer->Team != Victim->Team;
	if (bEnemyKill) Score[Killer->Team == 0 ? 0 : 1] += KillPoints;
	if (bEnemyKill && Killer->Team == 0) Cue(ERTCue::Kill);
	if (Victim->bHuman) Cue(ERTCue::Death);

	// Личные сообщения — тому, кого подбили, и тому, кто подбил
	ARTKrab* SkipVictim = nullptr;
	ARTKrab* SkipKiller = nullptr;
	if (Victim->bHuman)
	{
		Victim->StatDeaths++;
		Victim->RespawnIn = (float)Delay;
		SayTo(Victim, LOCTEXT("PlayerDown", "Нас подбили · снова в бой через 6 с"), false);
		SkipVictim = Victim;
	}
	if (bEnemyKill && Killer->bHuman)
	{
		Killer->StatKills++;
		SayTo(Killer, FText::Format(LOCTEXT("EnemyKilled", "Враг уничтожен: {0}"), Victim->Spec().Name), true);
		SkipKiller = Killer;
	}
	// Остальным: команде подбитого — потеря, противнику — успех
	const FText Lost = FText::Format(LOCTEXT("AllyLost", "Подбит союзник: {0}"), Victim->Spec().Name);
	const FText Won = FText::Format(LOCTEXT("EnemyKilledAlly", "Союзники подбили: {0}"), Victim->Spec().Name);
	Say(Vt == 0 ? Lost : Won, Vt != 0, Vt == 0 ? Won : Lost, Vt == 0, SkipVictim, SkipKiller);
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
		SayAll(FText::Format(Where, FText::AsNumber(Placed)), true);
	}
}

void ARTMatch::UpdateCrates(double Dt)
{
	ARTTide* Tide = ARTTide::Get(this);
	if (!Tide) return;
	if (Tide->PhaseIndex() != CratePhase) SpawnCrates(Tide->PhaseIndex());

	for (FRTCrate& Cr : Crates)
	{
		if (!Cr.bActive) continue;
		// Кто подъехал вплотную — забрал
		for (ARTKrab* V : AllVehicles)
		{
			if (!V || !V->bAlive) continue;
			const FVector Pos = V->PosRT();
			if (FMath::Square(Pos.X - Cr.X) + FMath::Square(Pos.Z - Cr.Z) > 5.0 * 5.0) continue;
			Cr.bActive = false;
			const int32 T = V->Team == 0 ? 0 : 1;
			Score[T] += CratePoints;
			GoalCrates[T]++;
			Cue(T == 0 ? ERTCue::CrateOurs : ERTCue::CrateTheirs);
			if (V->bHuman)
			{
				V->StatCrates++;
				SayTo(V, LOCTEXT("CrateMine", "Груз наш: +25 очков команде"), true);
			}
			const FText Ours = LOCTEXT("CrateOurs", "Союзники забрали груз");
			const FText Theirs = LOCTEXT("CrateTheirs", "Враги забрали груз");
			Say(T == 0 ? Ours : Theirs, T == 0, T == 0 ? Theirs : Ours, T == 1, V->bHuman ? V : nullptr);
			break;
		}
	}
}

void ARTMatch::UpdateCrateVisuals()
{
	ARTTide* Tide = ARTTide::Get(this);
	if (!Tide) return;
	const double Spin = GetWorld()->GetTimeSeconds();
	for (int32 I = 0; I < Crates.Num(); ++I)
	{
		const FRTCrate& Cr = Crates[I];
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
	// Каждому человеку — его отсчёт до возрождения (для экрана «Машина подбита»)
	for (ARTKrab* V : AllVehicles)
	{
		if (!V || !V->bHuman) continue;
		const double* Left = RespawnTimers.Find(TWeakObjectPtr<ARTKrab>(V));
		V->RespawnIn = Left ? (float)FMath::Max(0.0, *Left) : 0.f;
	}

	for (const TWeakObjectPtr<ARTKrab>& Weak : Ready)
	{
		RespawnTimers.Remove(Weak);
		ARTKrab* V = Weak.Get();
		if (!V) continue;
		const int32* Slot = Slots.Find(Weak);
		const FVector S = SpawnPoint(V, Slot ? *Slot : 0);
		V->Respawn(S.X, S.Y, S.Z);
		if (V->bHuman)
		{
			V->RespawnIn = 0;
			SayTo(V, LOCTEXT("PlayerBack", "Снова в бою"), true);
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
	TimeLeft = Length;
	Score[0] = Score[1] = 0;
	GoalCrates[0] = GoalCrates[1] = 0;
	HoldAll = 0;
	Elapsed = 0;
	bAllWas = false;
	CuePhase = 0;
	CueDone.Reset();
	if (const FRTMission* M = CurrentMission()) CueDone.SetNumZeroed(M->Cues.Num());
	Winner = -1;
	Kills = Deaths = BeaconsCaptured = ScrapEarned = CratesTaken = 0;
	CratePhase = -1;
	for (FRTCrate& Cr : Crates) Cr.bActive = false;
	PlayerRespawnIn = 0;
	RespawnTimers.Empty();
	Slots.Empty();
	SlotCount[0][0] = SlotCount[0][1] = SlotCount[1][0] = SlotCount[1][1] = 0;
	for (FRTBeacon& B : Beacons)
	{
		B.Owner = -1;
		B.Capture = 0;
		B.bFlooded = false;
	}
}

void ARTMatch::StartMatch(ERTVehicleType InPlayerType)
{
	// Бой начинает только сервер: один игрок — он сам, по сети — тот, кто создал игру
	if (!HasAuthority()) return;
	Mission = -1;
	Choice = -1;
	BeginMatch(InPlayerType);
}

const FRTMission* ARTMatch::CurrentMission() const
{
	const TArray<FRTMission>& All = RTCampaign::Missions();
	return All.IsValidIndex(Mission) ? &All[Mission] : nullptr;
}

void ARTMatch::StartCampaign(int32 Index, int32 InChoice, ERTVehicleType InPlayerType)
{
	// Кампания — только одиночная игра
	if (!HasAuthority() || GetNetMode() != NM_Standalone || !RTCampaign::Missions().IsValidIndex(Index)) return;
	Mission = Index;
	Choice = InChoice;
	BeginMatch(InPlayerType);
}

void ARTMatch::ApplyPhases(const TArray<float>& Durations)
{
	ARTTide* Tide = ARTTide::Get(this);
	if (!Tide) return;
	// Запоминаем длительности обычного боя один раз, до первой подмены
	if (DefaultPhases.Num() == 0)
	{
		for (const FRTTidePhase& Ph : Tide->Phases) DefaultPhases.Add(Ph.Duration);
	}
	const TArray<float>& Use = Durations.Num() == Tide->Phases.Num() ? Durations : DefaultPhases;
	for (int32 I = 0; I < Tide->Phases.Num() && I < Use.Num(); ++I) Tide->Phases[I].Duration = Use[I];
}

void ARTMatch::BeginMatch(ERTVehicleType InPlayerType)
{
	// Настройки боя: у кампании свои, у обычного боя — постоянные
	const FRTMission* M = CurrentMission();
	Length = M ? M->Length : MatchLength;
	WinScore = M ? M->ScoreToWin : ScoreToWin;
	FoeHandicap = M ? M->FoeHandicap : 1.2;
	ApplyPhases(M ? M->Phases : TArray<float>());
	ClearBots();
	ResetMatch();
	PlayerType = InPlayerType;
	ARTKrab* P = Player();
	if (P) P->SetLoadout(InPlayerType, PlayerArmorLevel); // броня с верфи: +20 % за уровень

	if (ARTTide* Tide = ARTTide::Get(this))
	{
		// Цикл прилива с начала: вода уже спала после шторма, впереди весь отлив. 300 с боя = один полный цикл
		Tide->T = Tide->Transition;
		Tide->bRunning = true;
	}

	AdoptHumans();
	TArray<ARTKrab*> H;
	Humans(H);
	for (ARTKrab* V : H) EnterBattle(V);
	SpawnBots();

	State = ERTMatchState::Playing;
	if (P) P->Start();
	OnStateChanged.Broadcast(State);
	SayAll(LOCTEXT("MatchGo2", "В бой! Маяки, груз и подбитые враги дают очки"), true);
	PushNet();
}

void ARTMatch::Finish(int32 Forced)
{
	TimeLeft = FMath::Max(0.0, TimeLeft);
	Winner = Forced >= -1 ? Forced : Score[0] > Score[1] ? 0 : Score[1] > Score[0] ? 1 : -1;
	RespawnTimers.Empty();
	State = ERTMatchState::Finished;

	// Все стоят: боты сами бросают управление вне боя, игроку выключаем ввод
	for (ARTKrab* V : AllVehicles)
	{
		if (!V) continue;
		V->Control.Throttle = 0;
		V->Control.Steer = 0;
		V->Control.bFire = false;
		V->RespawnIn = 0;
	}
	if (ARTKrab* P = Player())
	{
		P->bStarted = false;
		P->SetView(ERTView::Third);
	}
	if (ARTTide* Tide = ARTTide::Get(this)) Tide->bRunning = false;
	UpdateLocalView(); // лом за бой — у каждого игрока свой, считается из его личного счёта

	const FText Win = LOCTEXT("Victory", "Победа");
	const FText Lose = LOCTEXT("Defeat", "Поражение");
	const FText Draw = LOCTEXT("Draw", "Ничья");
	Say(Winner == 0 ? Win : Winner == 1 ? Lose : Draw, Winner == 0, Winner == 1 ? Win : Winner == 0 ? Lose : Draw, Winner == 1);
	OnStateChanged.Broadcast(State);
	PushNet();
}

void ARTMatch::ReturnToShipyard()
{
	if (!HasAuthority()) return;
	ClearBots();
	ResetMatch();
	State = ERTMatchState::Shipyard;
	ApplyPhases(TArray<float>()); // после кампании вода снова как в обычном бою
	if (ARTTide* Tide = ARTTide::Get(this))
	{
		// На верфи вода стоит: отлив
		Tide->bRunning = false;
		Tide->T = Tide->Transition;
	}
	TArray<ARTKrab*> H;
	Humans(H);
	for (ARTKrab* V : H)
	{
		if (V->bAdopted) Park(V);
	}
	OnStateChanged.Broadcast(State);
	PushNet();
}

// ---------------------------------------------------------------- кампания

void ARTMatch::Cue(ERTCue When, double Arg)
{
	const FRTMission* M = CurrentMission();
	if (!M || State != ERTMatchState::Playing) return;
	for (int32 I = 0; I < M->Cues.Num() && I < CueDone.Num(); ++I)
	{
		const FRTCue& C = M->Cues[I];
		if (CueDone[I] || C.When != When) continue;
		if (C.Line.Choice >= 0 && C.Line.Choice != Choice) continue;
		// Время и удержание — «уже наступило»; фаза — ровно эта; остальные события — любое
		const bool bDue = When == ERTCue::Time || When == ERTCue::Hold ? Arg >= C.Arg
			: When == ERTCue::PhaseChange ? FMath::RoundToInt(Arg) == FMath::RoundToInt(C.Arg)
			: true;
		if (!bDue) continue;
		CueDone[I] = true;
		UE_LOG(LogTemp, Log, TEXT("RTRadio: бой %d, %.0f с: %s"), Mission + 1, Elapsed, *C.Line.Text.ToString());
		OnRadio.Broadcast(C.Line);
		return; // одна реплика за событие: следующая прозвучит в другой раз
	}
}

void ARTMatch::UpdateCampaign(double Dt)
{
	const FRTMission* M = CurrentMission();
	if (!M) return;
	Elapsed += Dt;
	Cue(ERTCue::Time, Elapsed);

	ARTTide* Tide = ARTTide::Get(this);
	if (Tide && Tide->PhaseIndex() != CuePhase)
	{
		CuePhase = Tide->PhaseIndex();
		Cue(ERTCue::PhaseChange, CuePhase);
	}

	// Все три маяка наши?
	bool bAll = Beacons.Num() > 0;
	for (const FRTBeacon& B : Beacons) bAll = bAll && B.Owner == 0;
	if (bAll)
	{
		if (!bAllWas)
		{
			Cue(ERTCue::AllBeacons);
			// «Последний цикл»: станция получила синхронизацию — вода сразу идёт в шторм
			if (M->bStormOnAllBeacons && Tide && Tide->PhaseIndex() != 2 && Tide->Phases.Num() > 2) Tide->T = Tide->PhaseStart(2) + 0.001;
		}
		HoldAll += Dt;
		Cue(ERTCue::Hold, HoldAll);
	}
	else HoldAll = 0;
	bAllWas = bAll;

	// Цель боя
	switch (M->GoalType)
	{
	case ERTGoal::Crates:
		if (GoalCrates[0] >= M->GoalCount) Finish(0);
		else if (GoalCrates[1] >= M->GoalCount) Finish(1);
		else if (TimeLeft <= 0) Finish(GoalCrates[0] > GoalCrates[1] ? 0 : GoalCrates[1] > GoalCrates[0] ? 1 : -1);
		break;
	case ERTGoal::AllBeacons:
		if (HoldAll >= M->GoalCount) Finish(0);
		else if (TimeLeft <= 0) Finish(); // мачты не удержали — решают очки, чтобы не проиграть, ведя в счёте
		break;
	default:
		break;
	}
}

// ---------------------------------------------------------------- кадр

void ARTMatch::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	const double Dt = FMath::Min((double)DeltaSeconds, 0.1);

	if (!HasAuthority())
	{
		// Подключившийся телефон бой не считает: только показывает то, что прислал сервер
		const ARTTide* Tide = ARTTide::Get(this);
		const double Water = Tide ? Tide->Level() : 0.0;
		for (FRTBeacon& B : Beacons) B.bFlooded = B.bLowGround && Water - RT::GroundHeight(B.X, B.Z) > FloodDepth;
		if (ARTKrab* L = ARTKrab::Local(this))
		{
			// Ввод включён только в бою
			const bool bWant = State == ERTMatchState::Playing;
			if (bWant && !L->bStarted) L->Start();
			else if (!bWant && L->bStarted)
			{
				L->bStarted = false;
				L->SetView(ERTView::Third);
			}
		}
		UpdateLocalView();
		UpdateCrateVisuals();
		UpdateBeaconVisuals(Dt);
		return;
	}

	// Игрок мог выйти из сетевой игры — его машины больше нет
	AllVehicles.RemoveAll([](const TObjectPtr<ARTKrab>& V) { return !IsValid(V); });
	// Пешка игрока появляется позже матча (а по сети — в любой момент): ставим её на базу в первом же кадре
	AdoptHumans();

	if (State == ERTMatchState::Playing)
	{
		TimeLeft = FMath::Max(0.0, TimeLeft - Dt);
		UpdateBeacons(Dt);
		UpdateRespawns(Dt);
		UpdateTows(Dt);
		UpdateCrates(Dt);
		// Кампании — настоящее время кадра, как у прилива: иначе на медленном телефоне Смотритель «ошибается» в предсказании воды
		UpdateCampaign(DeltaSeconds);
		if (State == ERTMatchState::Playing && (TimeLeft <= 0 || Score[0] >= WinScore || Score[1] >= WinScore)) Finish();
	}

	if (bAutoStart)
	{
		// Сервер без экрана: бой начинается сам через 8 с после входа первого игрока, а итог сам сменяется верфью
		TArray<ARTKrab*> H;
		Humans(H);
		if (State == ERTMatchState::Shipyard)
		{
			AutoT = H.Num() > 0 ? AutoT + Dt : 0.0;
			if (AutoT > 8) { AutoT = 0; StartMatch(PlayerType); }
		}
		else if (State == ERTMatchState::Finished || H.Num() == 0)
		{
			AutoT += Dt;
			if (AutoT > 12 || H.Num() == 0) { AutoT = 0; ReturnToShipyard(); }
		}
	}

	UpdateLocalView();
	UpdateCrateVisuals();
	UpdateBeaconVisuals(Dt);
	PushNet();
}

#undef LOCTEXT_NAMESPACE
