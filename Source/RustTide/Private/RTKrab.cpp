#include "RTKrab.h"
#include "RTInput.h"
#include "RTWorld.h"
#include "RTTide.h"
#include "RTIsland.h"
#include "RTTarget.h"
#include "RTShell.h"
#include "RTEffects.h"
#include "Camera/CameraComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "GameFramework/Controller.h"
#include "GameFramework/PlayerController.h"
#include "Engine/GameViewportClient.h"
#include "Engine/LocalPlayer.h"
#include "EngineUtils.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Net/UnrealNetwork.h"
#include "Engine/Engine.h"
#include "RTMatch.h"

#define LOCTEXT_NAMESPACE "RustTide"

/** Ходовая часть: гусеницы, сдвоенные катки, ведущее колесо и ленивец (размеры в см, масштаб частей «Краба»). */
struct FRTRunningGear
{
	double TrackHalf = 1.38;                 // м
	FVector TrackScale = FVector::OneVector;
	int32 Wheels = 5;                        // пар катков на борт
	double WheelX0 = -188, WheelStep = 95, WheelZ = 43, PairOffset = 14;
	double GearScale = 1;                    // масштаб катков и колёс
	FVector2D Sprocket = FVector2D(242, 66); // (x, высота)
	FVector2D Idler = FVector2D(-248, 62);
};

namespace Tank
{
	constexpr double GunRate = 0.6;
	constexpr double GunMin = -0.14;     // ≈ −8°
	constexpr double GunMax = 0.35;      // ≈ +20°
	constexpr double MuzzleSpeed = 140;
	constexpr double Gravity = 9.81;
	constexpr double SpreadMin = 0.0035;
	constexpr double SpreadMove = 0.02;
	constexpr double SpreadTurret = 0.012;
	constexpr double SpreadShot = 0.02;
	constexpr double AimTime = 1.8;
	constexpr double WheelR = 0.37;      // каток «Краба»
	constexpr double SplashRadius = 4.5; // осколки по машинам, м от борта
	constexpr double SplashShare = 0.5;  // доля урона осколками у самого разрыва
	constexpr double BurnTime = 6;       // сколько горит подбитая машина
}

namespace Cam
{
	constexpr double MinDist = 6, MaxDist = 24;
	constexpr double KeyYawRate = 1.5, KeyPitchRate = 0.7; // рад/с, обзор стрелками
	constexpr float Fov = 60, FirstFov = 72;
	constexpr float ScopeZoom[2] = { 4, 8 };
	constexpr double MouseSens = 0.0035;
	constexpr double TouchTurn = 2.6; // рад за свайп во всю ширину экрана: на телефоне пикселей много, считать «на пиксель» нельзя
	constexpr double PitchMin = -0.55, PitchMax = 0.4;
}

namespace
{
	double Damp(double Cur, double Target, double Lambda, double Dt)
	{
		return FMath::Lerp(Cur, Target, 1.0 - FMath::Exp(-Lambda * Dt));
	}

	double Approach(double Cur, double Target, double Step)
	{
		return Cur < Target ? FMath::Min(Cur + Step, Target) : FMath::Max(Cur - Step, Target);
	}

	double AngleDelta(double A, double B)
	{
		return FMath::UnwindRadians(B - A);
	}

	/** Угол возвышения для попадания на дистанцию D с перепадом Dy. Настильная траектория. */
	double SolvePitch(double D, double Dy, bool& bInRange)
	{
		bInRange = true;
		if (D < 0.01) return 0;
		const double V2 = Tank::MuzzleSpeed * Tank::MuzzleSpeed;
		const double G = Tank::Gravity;
		const double Disc = V2 * V2 - G * (G * D * D + 2 * Dy * V2);
		if (Disc < 0)
		{
			bInRange = false;
			return UE_DOUBLE_PI / 4;
		}
		return FMath::Atan((V2 - FMath::Sqrt(Disc)) / (G * D));
	}

	UStaticMesh* KrabMesh(const TCHAR* Name)
	{
		return LoadObject<UStaticMesh>(nullptr, *FString::Printf(TEXT("/Game/RustTide/Vehicles/Krab/%s.%s"), Name, Name));
	}

	/** Кубик, цилиндр и шар из /Engine/BasicShapes: 1 м, центр посередине, цилиндр стоит по Z. */
	UStaticMesh* BasicShape(const TCHAR* Name)
	{
		return LoadObject<UStaticMesh>(nullptr, *FString::Printf(TEXT("/Engine/BasicShapes/%s.%s"), Name, Name));
	}

	UMaterialInterface* VehicleMat(const TCHAR* Name)
	{
		return LoadObject<UMaterialInterface>(nullptr, *FString::Printf(TEXT("/Game/RustTide/Materials/%s.%s"), Name, Name));
	}

	/** Краски одной машины. Paint — панели с цветом команды: свои зелёные, чужие из красного профлиста. */
	struct FVehiclePaint
	{
		UStaticMesh* Cube = nullptr;
		UStaticMesh* Cylinder = nullptr;
		UMaterialInterface* Armor = nullptr;
		UMaterialInterface* Dark = nullptr;
		UMaterialInterface* Steel = nullptr;
		UMaterialInterface* Olive = nullptr;
		UMaterialInterface* Rust = nullptr;
		UMaterialInterface* Paint = nullptr;
		UMaterialInterface* Flag = nullptr;
	};

	FVehiclePaint LoadPaint(int32 InTeam)
	{
		FVehiclePaint P;
		P.Cube = BasicShape(TEXT("Cube"));
		P.Cylinder = BasicShape(TEXT("Cylinder"));
		P.Armor = VehicleMat(TEXT("MI_Krab_Armor"));
		P.Dark = VehicleMat(TEXT("MI_Krab_DarkSteel"));
		P.Steel = VehicleMat(TEXT("MI_Krab_Steel"));
		P.Olive = VehicleMat(TEXT("MI_Krab_Olive"));
		P.Rust = VehicleMat(TEXT("MI_RT_Rust"));
		P.Paint = InTeam == 0 ? P.Armor : VehicleMat(TEXT("MI_RT_Container_0"));
		P.Flag = InTeam == 0 ? P.Armor : VehicleMat(TEXT("MI_RT_Flag"));
		return P;
	}

	/** Цилиндр лежит вдоль X (ось цилиндра Z после тангажа −90° смотрит вперёд). */
	const FRotator AlongX(-90, 0, 0);

	/** Мировая точка Unreal → метры (x, высота, z). */
	FVector ToRT(const FVector& P) { return FVector(P.X / RT::M, P.Z / RT::M, P.Y / RT::M); }

	TArray<FRTVehicleSpec> MakeSpecs()
	{
		TArray<FRTVehicleSpec> Out;
		Out.SetNum(3);

		// «Краб»: лёгкий танк-амфибия. Вброд до 1,5 м, глубже всплывает на понтонах и не стреляет
		FRTVehicleSpec& C = Out[(int32)ERTVehicleType::Crab];
		C.Name = LOCTEXT("VehCrab", "Краб");
		C.MaxSpeed = 11;     // ≈ 40 км/ч
		C.ReverseSpeed = 4.5;
		C.Accel = 7;
		C.Brake = 14;
		C.TurnRate = 1.15;
		C.TurretRate = 1.3;  // ≈ 75°/с
		C.Reload = 2.4;
		C.Damage = 40;
		C.MaxHp = 100;
		C.Radius = 2.4;
		C.CenterY = 1.2;
		C.Mass = 1;
		C.WadeDepth = 0.45;
		C.WadeSpeed = 6.5;
		C.FloatDepth = 1.5;
		C.FloatSpeed = 4.2;
		C.FloatTurn = 0.65;
		C.Draft = 0.55;
		C.bShootAfloat = false;

		// «Бульдозер»: тяжёлый танк, медленный и крепкий. Глубже 1 м заливает двигатель, не всплывает
		FRTVehicleSpec& B = Out[(int32)ERTVehicleType::Bulldozer];
		B.Name = LOCTEXT("VehBulldozer", "Бульдозер");
		B.MaxSpeed = 7;      // ≈ 25 км/ч
		B.ReverseSpeed = 3;
		B.Accel = 4;
		B.Brake = 10;
		B.TurnRate = 0.75;
		B.TurretRate = 0.85; // ≈ 50°/с
		B.Reload = 3.6;
		B.Damage = 75;
		B.MaxHp = 260;
		B.Radius = 3.0;
		B.CenterY = 1.4;
		B.Mass = 2.6;
		B.WadeDepth = 0.45;
		B.WadeSpeed = 4;
		B.Draft = 0;
		B.StallDepth = 1.0;
		B.StallRecover = 0.8;

		// «Гарпун»: торпедный катер. Полный ход с 2 м, всегда на плаву глубже 0,6 м, мельче — на мели
		FRTVehicleSpec& H = Out[(int32)ERTVehicleType::Harpoon];
		H.Name = LOCTEXT("VehHarpoon", "Гарпун");
		H.MaxSpeed = 15;     // ≈ 54 км/ч
		H.ReverseSpeed = 5;
		H.Accel = 6;
		H.Brake = 9;
		H.TurnRate = 0.95;
		H.TurretRate = 1.6;
		H.TurretArc = FMath::DegreesToRadians(150.0); // назад мешает рубка
		H.Reload = 2.0;
		H.Damage = 32;
		H.MaxHp = 110;
		H.Radius = 3.0;
		H.CenterY = 0.9;
		H.Mass = 0.8;
		H.WadeDepth = 0;
		H.WadeSpeed = 0;
		H.FloatSpeed = 15;
		H.FloatTurn = 1;
		H.Draft = 0.5;
		H.GroundDepth = 0.6;
		H.FullDepth = 2.0;
		return Out;
	}
}

FRTTouchLayout FRTTouchLayout::For(const FVector2D& V)
{
	FRTTouchLayout L;
	const float S = FMath::Clamp(V.Y / 420.f, 0.8f, 2.2f); // масштаб под экран
	const float Pad = 22.f * S;
	const float Big = 96.f * S;
	const float Small = 64.f * S;
	L.StickRadius = 70.f * S;
	L.Fire = FBox2D(FVector2D(V.X - Pad - Big, V.Y - Pad - Big), FVector2D(V.X - Pad, V.Y - Pad));
	L.Scope = FBox2D(FVector2D(V.X - Pad - Small, L.Fire.Min.Y - 12 * S - Small), FVector2D(V.X - Pad, L.Fire.Min.Y - 12 * S));
	L.View = FBox2D(FVector2D(L.Scope.Min.X - 12 * S - Small, L.Scope.Min.Y), FVector2D(L.Scope.Min.X - 12 * S, L.Scope.Max.Y));
	L.Skip = FBox2D(FVector2D(V.X - Pad - Small * 1.3f, Pad + 40 * S), FVector2D(V.X - Pad, Pad + 40 * S + Small * 0.6f));
	return L;
}

const FRTVehicleSpec& ARTKrab::Spec(ERTVehicleType InType)
{
	static const TArray<FRTVehicleSpec> Table = MakeSpecs();
	return Table[FMath::Clamp((int32)InType, 0, Table.Num() - 1)];
}

ARTKrab::ARTKrab()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PrePhysics;
	// Игрока сажает в машину ARTGameMode. Автозахват выключен: иначе каждый заспавненный бот отбирал бы управление
	AutoPossessPlayer = EAutoReceiveInput::Disabled;
	// Сеть: машину видят все и всегда (карта маленькая). Положение рассылаем своим снимком (Move), а не стандартным движением актёра
	bReplicates = true;
	bAlwaysRelevant = true;
	SetReplicatingMovement(false);
	SetNetUpdateFrequency(20.f);

	auto Point = [this](const TCHAR* Name, USceneComponent* Parent)
	{
		USceneComponent* C = CreateDefaultSubobject<USceneComponent>(Name);
		C->SetupAttachment(Parent);
		return C;
	};

	// Только каркас: точки крепления. Сетки ставит InitVehicle, у каждой машины свои
	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	RootComponent = Root;
	Body = Point(TEXT("Body"), Root);
	Turret = Point(TEXT("Turret"), Body);
	Gun = Point(TEXT("Gun"), Turret);
	Slide = Point(TEXT("Slide"), Gun);
	Muzzle = Point(TEXT("Muzzle"), Slide);
	Sight = Point(TEXT("Sight"), Gun);
	Hatch = Point(TEXT("Hatch"), Turret);

	Camera = CreateDefaultSubobject<UCameraComponent>(TEXT("Camera"));
	Camera->SetupAttachment(Root);
	Camera->SetUsingAbsoluteLocation(true);
	Camera->SetUsingAbsoluteRotation(true);
	Camera->SetFieldOfView(Cam::Fov);
	// Экспозиция фиксированная: автоподстройка на телефоне засвечивала кадр добела
	Camera->PostProcessSettings.bOverride_AutoExposureMethod = true;
	Camera->PostProcessSettings.AutoExposureMethod = AEM_Manual;
	Camera->PostProcessSettings.bOverride_AutoExposureApplyPhysicalCameraExposure = true;
	Camera->PostProcessSettings.AutoExposureApplyPhysicalCameraExposure = false;
	Camera->PostProcessSettings.bOverride_AutoExposureBias = true;
	Camera->PostProcessSettings.AutoExposureBias = -0.9f;
	Camera->PostProcessSettings.bOverride_BloomIntensity = true;
	Camera->PostProcessSettings.BloomIntensity = 0.6f;
	Camera->PostProcessSettings.bOverride_VignetteIntensity = true;
	Camera->PostProcessSettings.VignetteIntensity = 0.45f;
	Camera->PostProcessSettings.bOverride_FilmGrainIntensity = true;
	Camera->PostProcessSettings.FilmGrainIntensity = 0.08f;
	Camera->PostProcessSettings.bOverride_ColorSaturation = true;
	Camera->PostProcessSettings.ColorSaturation = FVector4(0.86, 0.86, 0.86, 1);
	Camera->PostProcessSettings.bOverride_SceneFringeIntensity = true;
	Camera->PostProcessSettings.SceneFringeIntensity = 0.25f;
}

void ARTKrab::BeginPlay()
{
	Super::BeginPlay();
	Tide = ARTTide::Get(this);
	Island = ARTIsland::Get(this);

	const FVector P = ToRT(GetActorLocation());
	X = P.X;
	Z = P.Z;
	Heading = FMath::DegreesToRadians(GetActorRotation().Yaw);
	LookYaw = Heading;
	Spread = Tank::SpreadMin;

	// Игрок, заспавненный без InitVehicle, получает «Краба» своей команды
	if (!bBuilt) InitVehicle(Type, Team);
	Settle();
	Control.AimPointUE = AheadUE();
	UpdateControlMode();
}

void ARTKrab::PossessedBy(AController* NewController)
{
	Super::PossessedBy(NewController);
	UpdateControlMode();
}

void ARTKrab::UnPossessed()
{
	Super::UnPossessed();
	UpdateControlMode();
}

void ARTKrab::UpdateControlMode()
{
	const APlayerController* PC = Cast<APlayerController>(GetController());
	// По сети на сервере есть контроллеры всех игроков, но ввод и камера — только у того, кто сидит за этим устройством
	bPlayerControlled = PC && PC->IsLocalController();
	if (HasAuthority()) bHuman = PC != nullptr;
	// Камера работает только у игрока, у ботов она лишняя
	if (Camera) Camera->SetActive(bPlayerControlled);
	if (!bPlayerControlled)
	{
		StickFinger = LookFinger = FireFinger = -1;
		StickOrigin.Reset();
		// Если игрок вышел из прицела чужими руками — вернуть модель
		for (UActorComponent* C : GetComponents())
		{
			if (UPrimitiveComponent* Prim = Cast<UPrimitiveComponent>(C)) Prim->SetVisibility(true);
		}
	}
}

// ---------------------------------------------------------------- машина

void ARTKrab::InitVehicle(ERTVehicleType InType, int32 InTeam)
{
	Type = InType;
	Team = InTeam;
	if (HasAuthority())
	{
		// Здоровье и «жива ли» решает сервер; копии на других устройствах получают их по сети
		NetType = (uint8)InType;
		NetTeam = (uint8)InTeam;
		Hp = MaxHp();
		bAlive = true;
	}
	BurnT = 0;
	Speed = YawRate = Accel = 0;
	TurretLocal = GunLocal = Recoil = 0;
	Reload = FMath::Min(Reload, Spec().Reload);
	BuildVisual();
	bBuilt = true;
	if (HasActorBegunPlay())
	{
		SetActorHiddenInGame(false);
		SetActorEnableCollision(true);
		Settle();
	}
}

bool ARTKrab::CanMove() const
{
	return bAlive && State != ERTTankState::Stalled && State != ERTTankState::Grounded;
}

bool ARTKrab::CanShoot() const
{
	return bAlive && (Spec().bShootAfloat || State != ERTTankState::Float);
}

FVector ARTKrab::CenterUE() const
{
	return GetActorLocation() + FVector(0, 0, Spec().CenterY * RT::M);
}

FVector ARTKrab::MuzzleDir() const
{
	return Muzzle ? Muzzle->GetForwardVector() : GetActorForwardVector();
}

FVector ARTKrab::AheadUE() const
{
	return CenterUE() + FVector(FMath::Cos(Heading), FMath::Sin(Heading), 0) * 100 * RT::M;
}

void ARTKrab::ApplyDamage(double Amount, ARTKrab* From)
{
	// Урон считает только сервер; на остальные устройства прочность приходит по сети
	if (!HasAuthority() || !bAlive || Amount <= 0) return;
	// Человек живучее ботов: иначе трое врагов разбирают его за несколько секунд. В дуэли людей фора меньше
	if (bHuman) Amount *= From && From->bHuman ? 0.7 : 0.4;
	// Вражеские боты бьют слабее союзных: игрок — новичок, бой должен быть выигрываемым
	else if (From && From->Team == 1 && !From->bHuman) Amount *= 0.9;
	Hp = FMath::Max(0.0, Hp - Amount);
	if (Hp > 0)
	{
		if (bHuman)
		{
			Notify(FText::Format(LOCTEXT("Hurt", "По нам попали · прочность {0} из {1}"),
				FText::AsNumber(FMath::CeilToInt(Hp)), FText::AsNumber(FMath::RoundToInt(MaxHp()))), false);
		}
		return;
	}

	// Подбита: взрыв, машина исчезает, на её месте горит
	bAlive = false;
	ShowDeath();
	if (bHuman) Notify(LOCTEXT("Wrecked", "Машина подбита"), false);
	OnDied.Broadcast(this, From);
}

void ARTKrab::ShowDeath()
{
	Speed = YawRate = Accel = 0;
	Control = FRTControl();
	BurnT = Tank::BurnTime;
	if (ARTEffects* Fx = ARTEffects::Get(this)) Fx->Explosion(CenterUE(), true);
	SetActorHiddenInGame(true);
	SetActorEnableCollision(false);
	if (bPlayerControlled) SetView(ERTView::Third);
}

void ARTKrab::Respawn(double InX, double InZ, double HeadingDeg)
{
	X = InX;
	Z = InZ;
	Heading = FMath::DegreesToRadians(HeadingDeg);
	Speed = YawRate = Accel = 0;
	TurretLocal = GunLocal = TurretSpin = Recoil = 0;
	PitchSway = PitchVel = RollSway = RollVel = 0;
	Hp = MaxHp();
	bAlive = true;
	BurnT = 0;
	Reload = Spec().Reload * 0.5;
	Spread = Tank::SpreadMin;
	Control = FRTControl();
	StalledFor = 0;
	if (bPlayerControlled) { LookYaw = Heading; LookPitch = StartPitch; }
	Turret->SetRelativeRotation(FRotator::ZeroRotator);
	Gun->SetRelativeRotation(FRotator::ZeroRotator);
	Body->SetRelativeRotation(FRotator::ZeroRotator);
	SetActorHiddenInGame(false);
	SetActorEnableCollision(true);
	Settle();
	Control.AimPointUE = AheadUE();
	PushPlace(true);
}

ARTKrab* ARTKrab::HitTest(UWorld* World, const FVector& P, const ARTKrab* Ignore)
{
	if (!World) return nullptr;
	for (TActorIterator<ARTKrab> It(World); It; ++It)
	{
		ARTKrab* V = *It;
		if (V == Ignore || !V->bAlive || !V->HasActorBegunPlay()) continue;
		if (FVector::Dist(V->CenterUE(), P) < V->Spec().Radius * RT::M) return V;
	}
	return nullptr;
}

bool ARTKrab::ApplyExplosion(UWorld* World, const FVector& At, ARTKrab* Direct, ARTKrab* From, double Damage, int32& OutKilled)
{
	OutKilled = 0;
	if (!World) return false;
	bool bHit = false;
	for (TActorIterator<ARTKrab> It(World); It; ++It)
	{
		ARTKrab* V = *It;
		if (V == From || !V->bAlive || !V->HasActorBegunPlay()) continue;
		// Осколки считаем от борта, а не от центра: корпус большой
		const double D = FMath::Max(0.0, FVector::Dist(V->CenterUE(), At) / RT::M - V->Spec().Radius * 0.5);
		const double Dmg = V == Direct ? Damage : D < Tank::SplashRadius ? Damage * Tank::SplashShare * (1 - D / Tank::SplashRadius) : 0;
		if (Dmg <= 0) continue;
		bHit = true;
		V->ApplyDamage(Dmg, From);
		if (!V->bAlive) OutKilled++;
	}
	return bHit;
}

float ARTKrab::ScopeZoom() const
{
	return View == ERTView::Scope ? Cam::ScopeZoom[ScopeZoomIndex] : 1.f;
}

double ARTKrab::ReloadTime() const
{
	return Spec().Reload;
}

TArray<ARTTarget*> ARTKrab::Targets() const
{
	TArray<ARTTarget*> Out;
	for (TActorIterator<ARTTarget> It(GetWorld()); It; ++It) Out.Add(*It);
	return Out;
}

TArray<ARTKrab*> ARTKrab::Others() const
{
	TArray<ARTKrab*> Out;
	for (TActorIterator<ARTKrab> It(GetWorld()); It; ++It)
	{
		if (*It != this && It->bAlive && It->HasActorBegunPlay()) Out.Add(*It);
	}
	return Out;
}

double ARTKrab::WaterY(double Px, double Pz) const
{
	return Tide ? Tide->WaterY(Px, Pz) : -100.0;
}

double ARTKrab::SurfaceY(double Px, double Pz) const
{
	return FMath::Max(RT::GroundHeight(Px, Pz), WaterY(Px, Pz));
}

void ARTKrab::SetView(ERTView NewView)
{
	View = NewView;
	ScopeZoomIndex = 0;
	if (View == ERTView::Third) CamDist = FMath::Max(CamDist, Cam::MinDist + 2);
}

// ---------------------------------------------------------------- ввод

void ARTKrab::ReadInput(float Dt)
{
	APlayerController* PC = Cast<APlayerController>(GetController());
	Control.Throttle = Control.Steer = 0;
	Control.bFire = false;
	// Вне боя (верфь, итог) ввод молчит: бой запускает меню через ARTMatch::StartMatch → Start()
	if (!PC || !bStarted) return;

	// Нажатия берём из событий контроллера (ARTPlayerController): опрос раз в кадр терял быстрые нажатия
	ARTPlayerController* RTPC = ARTPlayerController::Of(PC);
	auto Down = [PC, RTPC](const FKey& K) { return PC->IsInputKeyDown(K) || (RTPC && RTPC->KeyDown(K)); };
	auto Pressed = [PC, RTPC](const FKey& K) { return RTPC ? RTPC->KeyPressed(K) : PC->WasInputKeyJustPressed(K); };

	Control.Throttle = (Down(EKeys::W) ? 1 : 0) - (Down(EKeys::S) ? 1 : 0);
	Control.Steer = (Down(EKeys::D) ? 1 : 0) - (Down(EKeys::A) ? 1 : 0);

	double Mx = 0, My = 0;
	PC->GetInputMouseDelta(Mx, My);
	if (Mx != 0 || My != 0) bTouchMode = false;
	const double K = 1.0 / ScopeZoom();
	LookYaw += Mx * Cam::MouseSens * K;
	LookPitch = FMath::Clamp(LookPitch + My * Cam::MouseSens * K, Cam::PitchMin, Cam::PitchMax);
	// Стрелки крутят обзор: так можно играть с клавиатуры ноутбука без мыши
	const double KeyYaw = (Down(EKeys::Right) ? 1 : 0) - (Down(EKeys::Left) ? 1 : 0);
	const double KeyPitch = (Down(EKeys::Up) ? 1 : 0) - (Down(EKeys::Down) ? 1 : 0);
	LookYaw += KeyYaw * Cam::KeyYawRate * K * Dt;
	LookPitch = FMath::Clamp(LookPitch + KeyPitch * Cam::KeyPitchRate * K * Dt, Cam::PitchMin, Cam::PitchMax);

	if (Pressed(EKeys::RightMouseButton) || Pressed(EKeys::LeftShift)) SetView(View == ERTView::Scope ? ERTView::Third : ERTView::Scope);
	if (Pressed(EKeys::V)) SetView(View == ERTView::First ? ERTView::Third : ERTView::First);
	// Пропуск фазы прилива — только для отладки и автосъёмки (-RTDebug, -RTShots), в обычной игре кнопки нет
	static const bool bDebug = FParse::Param(FCommandLine::Get(), TEXT("RTDebug")) || FParse::Param(FCommandLine::Get(), TEXT("RTShots"));
	if (bDebug && Pressed(EKeys::T) && Tide) Tide->Skip();
	// Проверка кампании без прохождения: 9 — победа, 8 — поражение
	if (bDebug && Pressed(EKeys::Nine)) { if (ARTMatch* DbgMatch = ARTMatch::Get(this)) DbgMatch->DebugFinish(0); }
	if (bDebug && Pressed(EKeys::Eight)) { if (ARTMatch* DbgMatch = ARTMatch::Get(this)) DbgMatch->DebugFinish(1); }
	const bool bWheelUp = Pressed(EKeys::MouseScrollUp);
	const bool bWheelDown = Pressed(EKeys::MouseScrollDown);
	if (bWheelUp || bWheelDown)
	{
		if (View == ERTView::Scope)
		{
			if (bWheelUp && ScopeZoomIndex < 1) ScopeZoomIndex++;
			else if (bWheelDown) { if (ScopeZoomIndex > 0) ScopeZoomIndex--; else SetView(ERTView::Third); }
		}
		else if (View == ERTView::Third)
		{
			CamDist = FMath::Clamp(CamDist + (bWheelDown ? 1.5 : -1.5), Cam::MinDist, Cam::MaxDist);
			if (bWheelUp && CamDist <= Cam::MinDist + 0.01) SetView(ERTView::Scope);
		}
	}
	bool bFire = Down(EKeys::LeftMouseButton) || Down(EKeys::SpaceBar);

	// Короткие касания кнопок: берём из очереди событий, чтобы не терять быстрые тапы
	int32 TapX = 0, TapY = 0;
	PC->GetViewportSize(TapX, TapY);
	const FRTTouchLayout TapLayout = FRTTouchLayout::For(FVector2D(TapX, TapY));
	if (RTPC)
	{
		for (const FVector2D& Tap : RTPC->Taps)
		{
			bTouchMode = true;
			if (TapLayout.Fire.IsInside(Tap)) bFire = true;
			else if (TapLayout.Scope.IsInside(Tap)) SetView(View == ERTView::Scope ? ERTView::Third : ERTView::Scope);
			else if (TapLayout.View.IsInside(Tap)) SetView(View == ERTView::First ? ERTView::Third : ERTView::First);
			else if (bDebug && TapLayout.Skip.IsInside(Tap)) { if (Tide) Tide->Skip(); }
		}
		RTPC->Taps.Reset();
	}

	// Пальцы
	int32 SizeX = 0, SizeY = 0;
	PC->GetViewportSize(SizeX, SizeY);
	const FRTTouchLayout Layout = FRTTouchLayout::For(FVector2D(SizeX, SizeY));
	for (int32 F = 0; F < 5; ++F)
	{
		double Tx = 0, Ty = 0;
		bool bDown = false;
		PC->GetInputTouchState((ETouchIndex::Type)F, Tx, Ty, bDown);
		const FVector2D Pt(Tx, Ty);
		if (bDown && !TouchWasDown[F])
		{
			bTouchMode = true;
			if (Layout.Fire.IsInside(Pt)) FireFinger = F;
			else if (Layout.Scope.IsInside(Pt) || Layout.View.IsInside(Pt) || Layout.Skip.IsInside(Pt)) { /* кнопки обработаны выше по событию касания */ }
			else if (Tx < SizeX * 0.45 && StickFinger < 0) { StickFinger = F; StickOrigin = Pt; }
			else if (LookFinger < 0) { LookFinger = F; LookLast = Pt; }
		}
		if (bDown)
		{
			if (F == StickFinger && StickOrigin)
			{
				StickPoint = Pt;
				FVector2D D = (Pt - *StickOrigin) / Layout.StickRadius;
				if (D.Size() > 1) D.Normalize();
				Control.Throttle = FMath::Abs(D.Y) > 0.15 ? -D.Y : 0;
				Control.Steer = FMath::Abs(D.X) > 0.15 ? D.X : 0;
			}
			if (F == LookFinger)
			{
				const FVector2D D = Pt - LookLast;
				const double Sens = Cam::TouchTurn / FMath::Max(1.0, (double)SizeX);
				LookYaw += D.X * Sens * K;
				LookPitch = FMath::Clamp(LookPitch - D.Y * Sens * K, Cam::PitchMin, Cam::PitchMax);
				LookLast = Pt;
			}
			if (F == FireFinger) bFire = true;
		}
		else if (TouchWasDown[F])
		{
			if (F == StickFinger) { StickFinger = -1; StickOrigin.Reset(); }
			if (F == LookFinger) LookFinger = -1;
			if (F == FireFinger) FireFinger = -1;
		}
		TouchWasDown[F] = bDown;
	}

	Control.bFire = bFire;
}

// ---------------------------------------------------------------- езда

void ARTKrab::UpdateState()
{
	const FRTVehicleSpec& S = Spec();
	Depth = WaterY(X, Z) - RT::GroundHeight(X, Z);

	if (S.GroundDepth > 0)
	{
		// Катер: на плаву или на мели, с запасом, чтобы не дёргался на границе
		if (State == ERTTankState::Grounded) State = Depth > S.GroundDepth + 0.1 ? ERTTankState::Float : ERTTankState::Grounded;
		else State = Depth < S.GroundDepth ? ERTTankState::Grounded : ERTTankState::Float;
		return;
	}

	const ERTTankState Shallow = Depth > S.WadeDepth ? ERTTankState::Wade : ERTTankState::Land;
	if (S.StallDepth > 0)
	{
		// Тяжёлый танк: в глубокой воде заливает двигатель, заводится на мелководье
		if (State == ERTTankState::Stalled) State = Depth < S.StallRecover ? Shallow : ERTTankState::Stalled;
		else State = Depth > S.StallDepth ? ERTTankState::Stalled : Shallow;
		return;
	}

	if (S.FloatDepth > 0 && State == ERTTankState::Float)
	{
		if (Depth < S.FloatDepth - 0.2) State = Shallow;
	}
	else
	{
		State = S.FloatDepth > 0 && Depth > S.FloatDepth ? ERTTankState::Float : Shallow;
	}
}

void ARTKrab::Settle()
{
	// Сразу на землю или на воду, без всплытия со дна
	State = ERTTankState::Land;
	UpdateState();
	const double Ground = RT::GroundHeight(X, Z);
	Y = State == ERTTankState::Float ? FMath::Max(WaterY(X, Z) - Spec().Draft, Ground) : Ground;
	TiltQuat = FRotator(0, FMath::RadiansToDegrees(Heading), 0).Quaternion();
	SetActorLocationAndRotation(RT::ToUE(X, Y, Z), TiltQuat);
}

void ARTKrab::Drive(float Dt)
{
	const FRTVehicleSpec& S = Spec();
	UpdateState();

	// Предел скорости по глубине
	double Max = S.MaxSpeed;
	switch (State)
	{
	case ERTTankState::Wade:
		Max = S.WadeSpeed;
		break;
	case ERTTankState::Float:
		Max = S.FloatSpeed;
		// Катеру нужна глубина: на мелководье ползёт, чтобы не пропороть днище
		if (S.GroundDepth > 0 && S.FullDepth > S.GroundDepth)
		{
			Max *= FMath::Lerp(0.3, 1.0, FMath::Clamp((Depth - S.GroundDepth) / (S.FullDepth - S.GroundDepth), 0.0, 1.0));
		}
		break;
	case ERTTankState::Stalled:
	case ERTTankState::Grounded:
		Max = 0;
		break;
	default:
		break;
	}

	// Заглох или сел на мель — газ и руль не слушаются, машина тормозит
	const bool bMobile = CanMove();
	const double Throttle = bMobile ? FMath::Clamp(Control.Throttle, -1.0, 1.0) : 0.0;
	const double Steer = bMobile ? FMath::Clamp(Control.Steer, -1.0, 1.0) : 0.0;
	const double Target = Throttle >= 0 ? Throttle * Max : Throttle * S.ReverseSpeed * (Max / S.MaxSpeed);
	const bool bBraking = FMath::Abs(Target) < FMath::Abs(Speed) || FMath::Sign(Target) != FMath::Sign(Speed);
	const double Prev = Speed;
	Speed = Approach(Speed, Target, (bBraking ? S.Brake : S.Accel) * Dt);
	Accel = (Speed - Prev) / FMath::Max(Dt, 1e-4f);
	const double TurnK = State == ERTTankState::Float ? S.FloatTurn : State == ERTTankState::Wade ? 0.85 : 1.0;
	YawRate = Damp(YawRate, Steer * S.TurnRate * TurnK, 8, Dt);
	Heading += YawRate * Dt;
	X += FMath::Cos(Heading) * Speed * Dt;
	Z += FMath::Sin(Heading) * Speed * Dt;

	// Дома, контейнеры, мишени, другие машины, край карты
	if (Island && RT::ResolveCollisions(X, Z, Y, S.Radius, Island->Colliders)) Speed *= 0.9;
	for (ARTTarget* T : Targets())
	{
		if (!T->bAlive) continue;
		const FVector C = ToRT(T->GetActorLocation());
		const double Dx = X - C.X, Dz = Z - C.Z;
		const double D = FMath::Sqrt(Dx * Dx + Dz * Dz);
		const double MinD = T->Radius + S.Radius;
		if (D < MinD && D > 1e-4)
		{
			X = C.X + Dx / D * MinD;
			Z = C.Z + Dz / D * MinD;
			Speed *= 0.9;
		}
	}
	for (const ARTKrab* O : Others())
	{
		// Плывущий над затонувшим не цепляется
		if (FMath::Abs(O->Y - Y) > 3) continue;
		const FRTVehicleSpec& Os = O->Spec();
		const double Dx = X - O->X, Dz = Z - O->Z;
		const double D = FMath::Sqrt(Dx * Dx + Dz * Dz);
		const double MinD = S.Radius + Os.Radius;
		if (D >= MinD) continue;
		// Каждая машина отходит на свою долю перекрытия: лёгкую отбрасывает сильнее
		const double Share = Os.Mass / (S.Mass + Os.Mass);
		const double Nx = D > 1e-4 ? Dx / D : -FMath::Sin(Heading);
		const double Nz = D > 1e-4 ? Dz / D : FMath::Cos(Heading);
		X += Nx * (MinD - D) * Share;
		Z += Nz * (MinD - D) * Share;
		Speed *= 0.95;
	}
	const double Rc = FMath::Sqrt(X * X + Z * Z);
	if (Rc > RT::MapLimit)
	{
		X *= RT::MapLimit / Rc;
		Z *= RT::MapLimit / Rc;
	}

	// Высота: по земле (и по дну, если заглох) или по волне
	const double Ground = RT::GroundHeight(X, Z);
	const bool bFloat = State == ERTTankState::Float;
	Y = Damp(Y, bFloat ? FMath::Max(WaterY(X, Z) - S.Draft, Ground) : Ground, bFloat ? 5 : 18, Dt);
	if (!bFloat) Y = FMath::Max(Y, Ground - 0.05);

	// Наклон по склону или по волне
	auto H = [this, bFloat](double Px, double Pz) { return bFloat ? WaterY(Px, Pz) : RT::GroundHeight(Px, Pz); };
	const double Step = 1.8;
	const FVector NrmRT = FVector(H(X - Step, Z) - H(X + Step, Z), 2 * Step, H(X, Z - Step) - H(X, Z + Step)).GetSafeNormal();
	const FVector Up(NrmRT.X, NrmRT.Z, NrmRT.Y); // в осях Unreal
	const FVector Fwd(FMath::Cos(Heading), FMath::Sin(Heading), 0);
	const FMatrix Basis = FRotationMatrix::MakeFromXZ(Fwd, Up);
	TiltQuat = FQuat::Slerp(TiltQuat, Basis.ToQuat(), 1.0 - FMath::Exp(-(bFloat ? 4.0 : 9.0) * Dt));
	SetActorLocationAndRotation(RT::ToUE(X, Y, Z), TiltQuat);

	// Раскачка на подвеске: клюёт при разгоне и торможении, качается от выстрела
	PitchVel += ((-Accel * 0.006 - PitchSway) * 140 - PitchVel * 13) * Dt;
	PitchSway += PitchVel * Dt;
	RollVel += ((YawRate * Speed * 0.004 - RollSway) * 140 - RollVel * 13) * Dt;
	RollSway += RollVel * Dt;
	Body->SetRelativeRotation(FRotator(FMath::RadiansToDegrees(PitchSway), 0, FMath::RadiansToDegrees(RollSway)));

	// Катки крутятся, траки бегут; на поворотах борта с разной скоростью
	const double Vl = Speed + YawRate * TrackHalf;
	const double Vr = Speed - YawRate * TrackHalf;
	const double DegL = FMath::RadiansToDegrees(Vl * Dt / WheelRadius);
	const double DegR = FMath::RadiansToDegrees(Vr * Dt / WheelRadius);
	for (UStaticMeshComponent* W : WheelsL) W->AddLocalRotation(FRotator(-DegL, 0, 0));
	for (UStaticMeshComponent* W : WheelsR) W->AddLocalRotation(FRotator(-DegR, 0, 0));
	TrackOffL += Vl * Dt / TrackStretch;
	TrackOffR += Vr * Dt / TrackStretch;
	if (TrackMatL) TrackMatL->SetScalarParameterValue(TEXT("UOffset"), -FMath::Fmod(TrackOffL, 1000.0));
	if (TrackMatR) TrackMatR->SetScalarParameterValue(TEXT("UOffset"), -FMath::Fmod(TrackOffR, 1000.0));
}

// ---------------------------------------------------------------- наводка

void ARTKrab::Aim(float Dt, const FVector& AimPointUE)
{
	const FRTVehicleSpec& S = Spec();
	const FVector GunPos = ToRT(Gun->GetComponentLocation());
	const FVector AimRT = ToRT(AimPointUE);
	const double Dx = AimRT.X - GunPos.X;
	const double Dz = AimRT.Z - GunPos.Z;
	const double Pitch = SolvePitch(FMath::Sqrt(Dx * Dx + Dz * Dz), AimRT.Y - GunPos.Y, bInRange);
	const double Az = FMath::Atan2(Dz, Dx);
	// Нужное направление ствола переводим в систему корпуса
	const FVector WantUE(FMath::Cos(Az) * FMath::Cos(Pitch), FMath::Sin(Az) * FMath::Cos(Pitch), FMath::Sin(Pitch));
	const FVector Local = Body->GetComponentQuat().Inverse().RotateVector(WantUE);
	const double WantYaw = FMath::Atan2(Local.Y, Local.X);
	const double WantPitch = FMath::Clamp(FMath::Asin(FMath::Clamp(Local.Z, -1.0, 1.0)), Tank::GunMin, Tank::GunMax);

	const double MaxStep = S.TurretRate * Dt;
	double Step;
	if (S.TurretArc < UE_DOUBLE_PI)
	{
		// Башня с ограниченным сектором доворачивает в пределах сектора, а не через корму
		TurretLocal = FMath::UnwindRadians(TurretLocal);
		Step = FMath::Clamp(FMath::Clamp(WantYaw, -S.TurretArc, S.TurretArc) - TurretLocal, -MaxStep, MaxStep);
	}
	else
	{
		Step = FMath::Clamp(AngleDelta(TurretLocal, WantYaw), -MaxStep, MaxStep);
	}
	TurretLocal += Step;
	TurretSpin = FMath::Abs(Step) / FMath::Max(Dt, 1e-4f);
	GunLocal = Approach(GunLocal, WantPitch, Tank::GunRate * Dt);
	Turret->SetRelativeRotation(FRotator(0, FMath::RadiansToDegrees(TurretLocal), 0));
	Gun->SetRelativeRotation(FRotator(FMath::RadiansToDegrees(GunLocal), 0, 0));

	// Разброс: в движении расходится, на месте сводится
	const double Want = Tank::SpreadMin
		+ Tank::SpreadMove * FMath::Min(1.0, FMath::Abs(Speed) / S.MaxSpeed)
		+ Tank::SpreadMove * 0.5 * FMath::Min(1.0, FMath::Abs(YawRate) / S.TurnRate)
		+ Tank::SpreadTurret * FMath::Min(1.0, TurretSpin / S.TurretRate);
	Spread = Spread > Want ? Want + (Spread - Want) * FMath::Exp(-3.0 / Tank::AimTime * Dt) : Want;

	Recoil = Damp(Recoil, 0, 6, Dt);
	Slide->SetRelativeLocation(FVector(-Recoil * 100, 0, 0));
	Reload = FMath::Max(0.0, Reload - Dt);
}

void ARTKrab::Fire()
{
	if (!bAlive) return;
	if (!CanShoot())
	{
		if (BlockedMsgT <= 0)
		{
			OnMessage.Broadcast(LOCTEXT("Blocked", "На плаву пушка не стреляет. Выйди на мелководье"), false);
			BlockedMsgT = 2;
		}
		return;
	}
	if (Reload > 0) return;

	const FRTVehicleSpec& S = Spec();
	const FVector Pos = Muzzle->GetComponentLocation();
	FVector Dir = Muzzle->GetForwardVector();
	const double A = FMath::FRand() * UE_DOUBLE_TWO_PI;
	const double R = Spread * FMath::Sqrt(FMath::FRand());
	const FVector Side = FVector::CrossProduct(Dir, FVector::UpVector).GetSafeNormal();
	const FVector Up = FVector::CrossProduct(Side, Dir).GetSafeNormal();
	Dir = (Dir + Side * FMath::Cos(A) * R + Up * FMath::Sin(A) * R).GetSafeNormal();

	// Снаряд выпускает сервер и показывает всем. С подключившегося телефона выстрел сначала уходит на сервер
	if (HasAuthority()) MulticastShot(Pos, Dir);
	else ServerShot(Pos, Dir);

	Reload = S.Reload;
	Recoil = 0.45;
	Spread += Tank::SpreadShot;
	// Тяжёлую машину выстрел качает меньше
	const double Kick = 0.9 / FMath::Sqrt(S.Mass);
	PitchVel -= FMath::Cos(TurretLocal) * Kick;
	RollVel += FMath::Sin(TurretLocal) * Kick;
	Shake = FMath::Max(Shake, 0.7);
}

void ARTKrab::Start()
{
	if (bStarted) return;
	bStarted = true;
	Reload = 0.5; // клик старта не должен сразу стрелять
	if (Tide)
	{
		Tide->bRunning = true;
		Tide->OnPhaseChanged.Broadcast(Tide->Phase(), Tide->PhaseIndex());
	}
}

void ARTKrab::Tow(double InX, double InZ)
{
	X = InX;
	Z = InZ;
	Speed = YawRate = Accel = 0;
	StalledFor = 0;
	State = ERTTankState::Land;
	Settle();
	PushPlace(false);
	Notify(LOCTEXT("Towed", "Буксир вытащил машину на сухое место"), true);
}

void ARTKrab::DebugPlace(double InX, double InZ, double HeadingDeg, double LookYawDeg, double LookPitchDeg, ERTView InView)
{
	X = InX;
	Z = InZ;
	Heading = FMath::DegreesToRadians(HeadingDeg);
	LookYaw = FMath::DegreesToRadians(LookYawDeg);
	LookPitch = FMath::DegreesToRadians(LookPitchDeg);
	Speed = YawRate = 0;
	Settle();
	TurretLocal = FMath::UnwindRadians(LookYaw - Heading);
	SetView(InView);
}

void ARTKrab::AddShake(const FVector& At)
{
	const double D = FVector::Dist(At, Camera->GetComponentLocation()) / RT::M;
	Shake = FMath::Max(Shake, FMath::Max(0.0, 1.4 - D / 35));
}

void ARTKrab::PredictImpact()
{
	FVector P = ToRT(Muzzle->GetComponentLocation());
	const FVector D = Muzzle->GetForwardVector();
	FVector V(D.X * Tank::MuzzleSpeed, D.Z * Tank::MuzzleSpeed, D.Y * Tank::MuzzleSpeed); // в осях (x, высота, z)
	const TArray<ARTTarget*> Ts = Targets();
	const TArray<ARTKrab*> Vehicles = Others();
	const double Dt = 0.02;
	ImpactDist = 0;
	for (int32 I = 0; I < 250; ++I)
	{
		V.Y -= Tank::Gravity * Dt;
		P += V * Dt;
		ImpactDist += Tank::MuzzleSpeed * Dt;
		const FVector PointUE = RT::ToUE(P.X, P.Y, P.Z);
		bool bHit = P.Y < SurfaceY(P.X, P.Z) || (Island && RT::InsideCollider(P.X, P.Y, P.Z, Island->Colliders));
		for (ARTTarget* T : Ts)
		{
			if (T->bAlive && FVector::Dist(PointUE, T->Center()) < T->Radius * RT::M) bHit = true;
		}
		for (const ARTKrab* Veh : Vehicles)
		{
			if (FVector::Dist(PointUE, Veh->CenterUE()) < Veh->Spec().Radius * RT::M) bHit = true;
		}
		if (bHit) break;
	}
	ImpactUE = RT::ToUE(P.X, P.Y, P.Z);
}

double ARTKrab::Raycast(const FVector& OriginUE, const FVector& Dir, double MaxDist, FVector& OutUE) const
{
	const FVector O = ToRT(OriginUE);
	const FVector Dr(Dir.X, Dir.Z, Dir.Y);
	double Best = MaxDist;
	if (Island)
	{
		for (const RT::FCollider& C : Island->Colliders)
		{
			const FBox B(FVector(C.MinX, -10, C.MinZ), FVector(C.MaxX, C.Top, C.MaxZ));
			FVector Hit, HitN;
			float Time = 0;
			if (FMath::LineExtentBoxIntersection(B, O, O + Dr * MaxDist, FVector::ZeroVector, Hit, HitN, Time))
			{
				Best = FMath::Min(Best, (double)Time * MaxDist);
			}
		}
	}
	// Мишени и чужие машины — сферы
	auto Sphere = [&O, &Dr, &Best](const FVector& CenterRT, double Radius)
	{
		const FVector Oc = O - CenterRT;
		const double B = FVector::DotProduct(Oc, Dr);
		const double Disc = B * B - (Oc.SizeSquared() - Radius * Radius);
		if (Disc >= 0)
		{
			const double Hit = -B - FMath::Sqrt(Disc);
			if (Hit > 0) Best = FMath::Min(Best, Hit);
		}
	};
	for (ARTTarget* T : Targets())
	{
		if (T->bAlive) Sphere(ToRT(T->Center()), T->Radius);
	}
	for (const ARTKrab* Veh : Others())
	{
		Sphere(ToRT(Veh->CenterUE()), Veh->Spec().Radius);
	}
	// Рельеф и вода: шаги по лучу, затем уточнение делением пополам
	double Prev = 0;
	for (double S = 1.5; S < Best; S += 1.5)
	{
		FVector P = O + Dr * S;
		if (P.Y < SurfaceY(P.X, P.Z))
		{
			double Lo = Prev, Hi = S;
			for (int32 I = 0; I < 10; ++I)
			{
				const double Mid = (Lo + Hi) / 2;
				P = O + Dr * Mid;
				if (P.Y < SurfaceY(P.X, P.Z)) Hi = Mid; else Lo = Mid;
			}
			Best = Hi;
			break;
		}
		Prev = S;
	}
	const FVector P = O + Dr * Best;
	OutUE = RT::ToUE(P.X, P.Y, P.Z);
	return Best < MaxDist ? Best : -1;
}

// ---------------------------------------------------------------- камера

void ARTKrab::UpdateCamera(float Dt)
{
	const FVector Look(FMath::Cos(LookYaw) * FMath::Cos(LookPitch), FMath::Sin(LookYaw) * FMath::Cos(LookPitch), FMath::Sin(LookPitch));
	FVector CamPos;
	if (View == ERTView::Third)
	{
		const FVector Anchor = GetActorLocation() + FVector(0, 0, 260);
		CamDistSmooth = Damp(CamDistSmooth, CamDist, 10, Dt);
		double D = CamDistSmooth;
		// Камера не уходит под землю, под воду и в стены
		for (int32 I = 0; I < 12; ++I)
		{
			const FVector P = ToRT(Anchor - Look * D * RT::M);
			bool bBlocked = P.Y < SurfaceY(P.X, P.Z) + 0.6;
			if (Island)
			{
				for (const RT::FCollider& C : Island->Colliders)
				{
					if (P.Y < C.Top + 0.5 && P.X > C.MinX - 0.5 && P.X < C.MaxX + 0.5 && P.Z > C.MinZ - 0.5 && P.Z < C.MaxZ + 0.5) { bBlocked = true; break; }
				}
			}
			if (!bBlocked) break;
			D *= 0.82;
		}
		CamPos = Anchor - Look * D * RT::M + FVector(0, 0, (1.2 + D * 0.06) * RT::M);
		const FVector P = ToRT(CamPos);
		const double Floor = SurfaceY(P.X, P.Z) + 0.6;
		if (P.Y < Floor) CamPos.Z = Floor * RT::M;
	}
	else
	{
		CamPos = (View == ERTView::First ? Hatch : Sight)->GetComponentLocation();
	}

	// В прицеле своя машина не мешает
	const bool bHide = View == ERTView::Scope;
	for (UActorComponent* C : GetComponents())
	{
		if (UPrimitiveComponent* Prim = Cast<UPrimitiveComponent>(C)) Prim->SetVisibility(!bHide);
	}

	const float WantFov = View == ERTView::First ? Cam::FirstFov : View == ERTView::Scope ? Cam::Fov / ScopeZoom() : Cam::Fov;
	Camera->SetFieldOfView(Damp(Camera->FieldOfView, WantFov, 14, Dt));

	FRotator Rot = Look.Rotation();
	if (Shake > 0.001)
	{
		const double S = Shake * (View == ERTView::Scope ? 0.25 : 1.0);
		Rot.Pitch += (FMath::FRand() - 0.5) * S * 2.3;
		Rot.Yaw += (FMath::FRand() - 0.5) * S * 2.3;
		Shake *= FMath::Exp(-6.0 * Dt);
	}
	Camera->SetWorldLocationAndRotation(CamPos, Rot);
}

// ---------------------------------------------------------------- эффекты под гусеницами

void ARTKrab::UpdateFx(float Dt)
{
	ARTEffects* Fx = ARTEffects::Get(this);
	if (!Fx) return;
	FxTimer -= Dt;
	if (FxTimer > 0) return;
	FxTimer = 0.045;
	const double Power = FMath::Min(1.0, FMath::Abs(Accel) / 6 + FMath::Abs(Speed) / 14);
	for (const FVector& E : Exhausts) Fx->Exhaust(Body->GetComponentTransform().TransformPosition(E), Power);
	if (FMath::Abs(Speed) < 1.5) return;
	const FVector Fwd(FMath::Cos(Heading), FMath::Sin(Heading), 0);
	const FVector Right(-Fwd.Y, Fwd.X, 0);
	for (int32 Side : { -1, 1 })
	{
		const FVector P = GetActorLocation() - Fwd * FxBack + Right * Side * FxSide;
		const double Px = P.X / RT::M, Pz = P.Y / RT::M;
		if (State == ERTTankState::Land)
		{
			if (FMath::Abs(Speed) > 2.5) Fx->Dust(FVector(P.X, P.Y, RT::GroundHeight(Px, Pz) * RT::M), FMath::Min(1.0, FMath::Abs(Speed) / 10));
		}
		else
		{
			Fx->Wake(FVector(P.X, P.Y, WaterY(Px, Pz) * RT::M));
		}
	}
}

void ARTKrab::UpdateWreck(float Dt)
{
	// Подбитая машина горит на месте, пока не потушит вода
	BurnT -= Dt;
	FxTimer -= Dt;
	if (BurnT <= 0 || FxTimer > 0) return;
	FxTimer = 0.05;
	const FVector C = CenterUE();
	if (WaterY(X, Z) * RT::M > C.Z) return;
	if (ARTEffects* Fx = ARTEffects::Get(this)) Fx->Burn(C);
}

// ---------------------------------------------------------------- кадр

void ARTKrab::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!Tide) Tide = ARTTide::Get(this);
	if (!Island) Island = ARTIsland::Get(this);
	if (!bBuilt) InitVehicle(Type, Team);
	const float Dt = FMath::Min(DeltaSeconds, 0.05f);

	// На подключившемся телефоне контроллер приходит по сети позже машины: ловим момент, когда она стала «нашей»
	{
		const APlayerController* PC = Cast<APlayerController>(GetController());
		if ((PC && PC->IsLocalController()) != bPlayerControlled) UpdateControlMode();
	}
	const bool bAuth = HasAuthority();
	// Кто считает эту машину: своё устройство — за своего игрока, сервер — за ботов. Остальные ведут копию по снимкам из сети
	const bool bSim = bPlayerControlled || (bAuth && !bHuman);

	// Игроку Control заполняет ввод, боту — внешний класс до этого кадра
	if (bPlayerControlled) ReadInput(Dt);
	if (!bSim) NetFollow(Dt);
	if (!bAuth) StalledFor = bAlive && State == ERTTankState::Stalled ? StalledFor + Dt : 0.0;

	if (bAlive)
	{
		Drive(Dt);
		if (bPlayerControlled)
		{
			// Куда смотрит перекрестие
			const FVector CamLoc = Camera->GetComponentLocation();
			const FVector LookDir = Camera->GetForwardVector();
			FVector AimPoint;
			if (Raycast(CamLoc, LookDir, 900, AimPoint) < 0) AimPoint = CamLoc + LookDir * 900 * RT::M;
			// Помощь в прицеливании: если враг почти под перекрестием и его видно — целимся в его центр.
			// На телефоне пальцем точно не попасть, так делают все мобильные шутеры.
			const double AssistCos = FMath::Cos(FMath::DegreesToRadians(View == ERTView::Scope ? 1.5 : 4.5));
			double BestCos = AssistCos;
			const double HitDist = FVector::Dist(CamLoc, AimPoint);
			for (TActorIterator<ARTKrab> It(GetWorld()); It; ++It)
			{
				const ARTKrab* E = *It;
				if (E == this || !E->bAlive || E->Team == Team) continue;
				const FVector To = E->CenterUE() - CamLoc;
				const double D = To.Size();
				if (D < 1 || D > 220 * RT::M || D > HitDist + E->Spec().Radius * RT::M + 150) continue; // закрыт стеной или землёй
				const double C = FVector::DotProduct(To / D, LookDir);
				if (C > BestCos)
				{
					BestCos = C;
					AimPoint = E->CenterUE();
				}
			}
			Control.AimPointUE = AimPoint;
		}
		Aim(Dt, Control.AimPointUE);
		AimDist = FVector::Dist(Gun->GetComponentLocation(), Control.AimPointUE) / RT::M;
		if (bSim && Control.bFire) Fire();
		UpdateFx(Dt);
	}
	else
	{
		UpdateWreck(Dt);
	}

	if (bPlayerControlled)
	{
		UpdateCamera(Dt);
		PredictImpact();
	}
	BlockedMsgT -= Dt;

	// Сеть: кто считает машину сам, тот рассылает её снимок. Сервер — всем, телефон игрока — серверу 20 раз в секунду
	if (bSim)
	{
		if (bAuth) Move = MakeMove();
		else if ((NetSendT -= DeltaSeconds) <= 0)
		{
			NetSendT = 0.05;
			ServerMove(MakeMove());
		}
	}
}

// ---------------------------------------------------------------- сеть

void ARTKrab::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(ARTKrab, Hp);
	DOREPLIFETIME(ARTKrab, HpBonus);
	DOREPLIFETIME(ARTKrab, bAlive);
	DOREPLIFETIME(ARTKrab, bHuman);
	DOREPLIFETIME(ARTKrab, NetType);
	DOREPLIFETIME(ARTKrab, NetTeam);
	// Хозяину машины его же снимок не нужен: он считает её сам
	DOREPLIFETIME_CONDITION(ARTKrab, Move, COND_SkipOwner);
	DOREPLIFETIME(ARTKrab, StatKills);
	DOREPLIFETIME(ARTKrab, StatDeaths);
	DOREPLIFETIME(ARTKrab, StatBeacons);
	DOREPLIFETIME(ARTKrab, StatCrates);
	DOREPLIFETIME(ARTKrab, RespawnIn);
}

ARTKrab* ARTKrab::Local(const UObject* WorldContext)
{
	UWorld* World = WorldContext ? WorldContext->GetWorld() : nullptr;
	APlayerController* PC = World && GEngine ? GEngine->GetFirstLocalPlayerController(World) : nullptr;
	return PC ? Cast<ARTKrab>(PC->GetPawn()) : nullptr;
}

void ARTKrab::Notify(const FText& Msg, bool bHit)
{
	if (bPlayerControlled) OnMessage.Broadcast(Msg, bHit);
	else if (HasAuthority() && bHuman) ClientNotify(Msg.ToString(), bHit);
}

void ARTKrab::ClientNotify_Implementation(const FString& Msg, bool bHit)
{
	OnMessage.Broadcast(FText::FromString(Msg), bHit);
}

void ARTKrab::ClientFeed_Implementation(const FString& Msg, bool bGood)
{
	if (ARTMatch* Match = ARTMatch::Get(this)) Match->OnEvent.Broadcast(FText::FromString(Msg), bGood);
}

void ARTKrab::SetLoadout(ERTVehicleType InType, int32 ArmorLevel)
{
	ArmorLevel = FMath::Clamp(ArmorLevel, 0, 3);
	if (HasAuthority())
	{
		WantType = InType;
		HpBonus = 1.0 + 0.2 * ArmorLevel;
		return;
	}
	// С телефона — только когда выбор изменился
	if (SentType == (int32)InType && SentArmor == ArmorLevel) return;
	SentType = (int32)InType;
	SentArmor = ArmorLevel;
	ServerLoadout((uint8)InType, (uint8)ArmorLevel);
}

void ARTKrab::ServerLoadout_Implementation(uint8 InType, uint8 ArmorLevel)
{
	WantType = (ERTVehicleType)FMath::Clamp((int32)InType, 0, 2);
	HpBonus = 1.0 + 0.2 * FMath::Clamp((int32)ArmorLevel, 0, 3);
}

FRTNetMove ARTKrab::MakeMove() const
{
	FRTNetMove M;
	M.X = (float)X;
	M.Z = (float)Z;
	M.Heading = (float)Heading;
	M.Speed = (float)Speed;
	M.Throttle = (float)Control.Throttle;
	M.Steer = (float)Control.Steer;
	M.Aim = Control.AimPointUE;
	M.Seq = PlaceSeq;
	return M;
}

void ARTKrab::AcceptMove()
{
	NetX = Move.X;
	NetZ = Move.Z;
	NetHeading = Move.Heading;
	NetSpeed = Move.Speed;
	NetAge = 0;
	bNetHave = true;
}

void ARTKrab::OnRep_Move()
{
	AcceptMove();
}

void ARTKrab::ServerMove_Implementation(const FRTNetMove& In)
{
	// Снимок, отправленный до возрождения или буксира, уже неверен
	if (In.Seq != PlaceSeq)
	{
		// Телефон долго шлёт старый номер — значит, сообщение о перестановке до него не дошло. Повторяем
		if (++SeqMisses > 40)
		{
			SeqMisses = 0;
			ClientPlace(PlaceSeq, (float)X, (float)Z, (float)Heading, false);
		}
		return;
	}
	SeqMisses = 0;
	Move = In;
	AcceptMove();
	// Раз в 10 с — строка в журнал сервера: видно, что положение игрока доходит
	if ((NetLogT -= 0.05) <= 0)
	{
		NetLogT = 10;
		UE_LOG(LogTemp, Display, TEXT("RTNet: игрок %s команда %d x=%.1f z=%.1f прочность %.0f"), *GetName(), Team, In.X, In.Z, Hp);
	}
}

void ARTKrab::NetFollow(float Dt)
{
	// Копия чужой машины: едет сама по тем же законам с чужим газом и рулём, а мы плавно подтягиваем её к присланной точке
	Control.Throttle = Move.Throttle;
	Control.Steer = Move.Steer;
	Control.AimPointUE = Move.Aim;
	Control.bFire = false;
	if (!bNetHave || !bAlive) return;
	NetAge += Dt;
	if (NetAge < 0.25)
	{
		// Между снимками цель едет дальше прежним курсом
		NetX += FMath::Cos(NetHeading) * NetSpeed * Dt;
		NetZ += FMath::Sin(NetHeading) * NetSpeed * Dt;
	}
	const double Ex = NetX - X, Ez = NetZ - Z;
	if (bNetSnap || Ex * Ex + Ez * Ez > 6.0 * 6.0)
	{
		bNetSnap = false;
		X = NetX;
		Z = NetZ;
		Heading = NetHeading;
		Speed = NetSpeed;
		Settle();
		return;
	}
	const double A = 1.0 - FMath::Exp(-8.0 * Dt);
	X += Ex * A;
	Z += Ez * A;
	Heading += AngleDelta(Heading, NetHeading) * A;
	Speed += (NetSpeed - Speed) * A;
}

void ARTKrab::PushPlace(bool bResetLook)
{
	NetX = X;
	NetZ = Z;
	NetHeading = Heading;
	NetSpeed = 0;
	NetAge = 0;
	if (!HasAuthority()) return;
	if (bHuman && !bPlayerControlled)
	{
		// Машиной управляет подключившийся телефон: он считает её сам, поэтому новое место ему надо сообщить
		PlaceSeq++;
		ClientPlace(PlaceSeq, (float)X, (float)Z, (float)Heading, bResetLook);
	}
	Move = MakeMove();
}

void ARTKrab::ClientPlace_Implementation(uint8 Seq, float InX, float InZ, float HeadingRad, bool bResetLook)
{
	PlaceSeq = Seq;
	X = InX;
	Z = InZ;
	Heading = HeadingRad;
	Speed = YawRate = Accel = 0;
	StalledFor = 0;
	if (bResetLook)
	{
		TurretLocal = GunLocal = TurretSpin = Recoil = 0;
		PitchSway = PitchVel = RollSway = RollVel = 0;
		Reload = Spec().Reload * 0.5;
		Spread = Tank::SpreadMin;
		LookYaw = Heading;
		LookPitch = StartPitch;
		Turret->SetRelativeRotation(FRotator::ZeroRotator);
		Gun->SetRelativeRotation(FRotator::ZeroRotator);
		Body->SetRelativeRotation(FRotator::ZeroRotator);
	}
	Settle();
	Control.AimPointUE = AheadUE();
}

void ARTKrab::ServerShot_Implementation(const FVector_NetQuantize& Pos, const FVector_NetQuantizeNormal& Dir)
{
	// Небольшой допуск: часы перезарядки на телефоне и на сервере идут не кадр в кадр
	if (!bAlive || Reload > 0.4) return;
	Reload = Spec().Reload;
	UE_LOG(LogTemp, Display, TEXT("RTNet: выстрел игрока %s"), *GetName());
	MulticastShot(Pos, Dir);
}

void ARTKrab::MulticastShot_Implementation(const FVector_NetQuantize& Pos, const FVector_NetQuantizeNormal& Dir)
{
	const FVector D = FVector(Dir).GetSafeNormal();
	ARTShell::Launch(GetWorld(), Pos, D * Tank::MuzzleSpeed, this);
	if (ARTEffects* Fx = ARTEffects::Get(this)) Fx->Muzzle(Pos, D, RT::GroundHeight(Pos.X / RT::M, Pos.Y / RT::M) * RT::M);
	// Откат ствола на копиях; у стрелявшего он уже есть
	Recoil = FMath::Max(Recoil, 0.45);
}

void ARTKrab::OnRep_Alive()
{
	if (!bAlive)
	{
		ShowDeath();
		return;
	}
	// Вернулась в бой: показать и поставить сразу в новую точку
	BurnT = 0;
	bNetSnap = true;
	Turret->SetRelativeRotation(FRotator::ZeroRotator);
	Gun->SetRelativeRotation(FRotator::ZeroRotator);
	Body->SetRelativeRotation(FRotator::ZeroRotator);
	SetActorHiddenInGame(false);
	SetActorEnableCollision(true);
}

void ARTKrab::OnRep_Vehicle()
{
	if (bBuilt && (uint8)Type == NetType && Team == (int32)NetTeam) return;
	InitVehicle((ERTVehicleType)FMath::Clamp((int32)NetType, 0, 2), NetTeam);
}

// ---------------------------------------------------------------- сборка модели

UStaticMeshComponent* ARTKrab::Part(USceneComponent* Parent, UStaticMesh* Mesh, const FVector& Loc, const FVector& Scale, const FRotator& Rot, UMaterialInterface* Material)
{
	if (!Mesh || !Parent) return nullptr;
	UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(this);
	C->SetMobility(EComponentMobility::Movable);
	C->SetStaticMesh(Mesh);
	C->SetupAttachment(Parent);
	C->SetRelativeLocationAndRotation(Loc, Rot);
	C->SetRelativeScale3D(Scale);
	C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	C->SetGenerateOverlapEvents(false);
	if (Material)
	{
		for (int32 I = 0; I < C->GetNumMaterials(); ++I) C->SetMaterial(I, Material);
	}
	C->RegisterComponent();
	Parts.Add(C);
	return C;
}

void ARTKrab::BuildVisual()
{
	// Пересборка: старые части долой (InitVehicle можно звать и после BeginPlay)
	for (UStaticMeshComponent* C : Parts)
	{
		if (C) C->DestroyComponent();
	}
	Parts.Reset();
	WheelsL.Reset();
	WheelsR.Reset();
	TrackMatL = nullptr;
	TrackMatR = nullptr;
	Exhausts.Reset();
	TrackHalf = 1.38;
	WheelRadius = Tank::WheelR;
	TrackStretch = 1;
	Turret->SetRelativeRotation(FRotator::ZeroRotator);
	Gun->SetRelativeRotation(FRotator::ZeroRotator);
	Slide->SetRelativeLocation(FVector::ZeroVector);

	switch (Type)
	{
	case ERTVehicleType::Bulldozer: BuildBulldozer(); break;
	case ERTVehicleType::Harpoon: BuildHarpoon(); break;
	default: BuildCrab(); break;
	}
}

void ARTKrab::BuildRunningGear(const FRTRunningGear& G)
{
	TrackHalf = G.TrackHalf;
	WheelRadius = Tank::WheelR * G.GearScale;
	TrackStretch = G.TrackScale.X;
	const double Ty = G.TrackHalf * 100;
	UStaticMeshComponent* TrackL = Part(Body, KrabMesh(TEXT("SM_Krab_Track_L")), FVector(0, -Ty, 0), G.TrackScale);
	UStaticMeshComponent* TrackR = Part(Body, KrabMesh(TEXT("SM_Krab_Track_R")), FVector(0, Ty, 0), G.TrackScale);
	if (TrackL) TrackMatL = TrackL->CreateDynamicMaterialInstance(0);
	if (TrackR) TrackMatR = TrackR->CreateDynamicMaterialInstance(0);

	UStaticMesh* Wheel = KrabMesh(TEXT("SM_Krab_RoadWheel"));
	UStaticMesh* Sprocket = KrabMesh(TEXT("SM_Krab_Sprocket"));
	UStaticMesh* Idler = KrabMesh(TEXT("SM_Krab_Idler"));
	const FVector GearScale(G.GearScale);
	for (int32 Side : { -1, 1 })
	{
		auto& List = Side < 0 ? WheelsL : WheelsR;
		auto Add = [&List](UStaticMeshComponent* C) { if (C) List.Add(C); };
		for (int32 I = 0; I < G.Wheels; ++I)
		{
			for (double Off : { -G.PairOffset, G.PairOffset })
			{
				Add(Part(Body, Wheel, FVector(G.WheelX0 + I * G.WheelStep, Side * Ty + Off, G.WheelZ), GearScale));
			}
		}
		Add(Part(Body, Sprocket, FVector(G.Sprocket.X, Side * Ty, G.Sprocket.Y), GearScale));
		Add(Part(Body, Idler, FVector(G.Idler.X, Side * Ty, G.Idler.Y), GearScale));
	}
}

void ARTKrab::AddFlag(USceneComponent* Parent, const FVector& Base, double Height)
{
	// Флажок команды: свои — зелёный, чужие — красный. Видно издалека, кто есть кто
	const FVehiclePaint M = LoadPaint(Team);
	Part(Parent, M.Cylinder, Base + FVector(0, 0, Height / 2), FVector(0.05, 0.05, Height / 100), FRotator::ZeroRotator, M.Dark);
	Part(Parent, M.Cube, Base + FVector(-40, 0, Height - 25), FVector(0.75, 0.03, 0.45), FRotator::ZeroRotator, M.Flag);
}

void ARTKrab::BuildCrab()
{
	// «Краб» целиком из импортированных частей
	Part(Body, KrabMesh(TEXT("SM_Krab_Hull")));
	Turret->SetRelativeLocation(FVector(-25, 0, 140));
	Part(Turret, KrabMesh(TEXT("SM_Krab_Turret")));
	Gun->SetRelativeLocation(FVector(100, 0, 36));
	Part(Slide, KrabMesh(TEXT("SM_Krab_Gun")));
	Muzzle->SetRelativeLocation(FVector(370, 0, 0));
	Sight->SetRelativeLocation(FVector(-45, 52, 42));
	Hatch->SetRelativeLocation(FVector(-35, -42, 175));

	BuildRunningGear(FRTRunningGear()); // по 5 сдвоенных катков, ведущее колесо и ленивец на борт
	Exhausts = { FVector(-260, -75, 175), FVector(-260, 75, 175) };
	FxBack = 280;
	FxSide = 140;

	const FVehiclePaint M = LoadPaint(Team);
	if (Team != 0)
	{
		// Чужой «Краб»: красные ящики на бортах и корзина башни
		for (int32 Side : { -1, 1 })
		{
			Part(Body, M.Cube, FVector(-120, Side * 138, 156), FVector(1.26, 0.54, 0.38), FRotator::ZeroRotator, M.Paint);
		}
		Part(Turret, M.Cube, FVector(-148, 0, 38), FVector(0.6, 1.76, 0.44), FRotator::ZeroRotator, M.Paint);
	}
	AddFlag(Turret, FVector(-150, 62, 58), 170);
}

void ARTKrab::BuildBulldozer()
{
	// Тяжёлый танк: широкий коробчатый корпус, отвал спереди, большая башня, толстый ствол.
	// Кубик и цилиндр — 1 м, поэтому масштаб = размер в метрах
	const FVehiclePaint M = LoadPaint(Team);
	const FRotator Zero = FRotator::ZeroRotator;

	FRTRunningGear G;
	G.TrackHalf = 1.75;
	G.TrackScale = FVector(1.1, 1.35, 1.25);
	G.Wheels = 6;
	G.WheelX0 = -220;
	G.WheelStep = 88;
	G.WheelZ = 54;
	G.PairOffset = 19;
	G.GearScale = 1.25;
	G.Sprocket = FVector2D(266, 82);
	G.Idler = FVector2D(-273, 78);
	BuildRunningGear(G);

	// Корпус
	Part(Body, M.Cube, FVector(0, 0, 95), FVector(6.0, 2.6, 1.0), Zero, M.Armor);                 // нижний корпус
	Part(Body, M.Cube, FVector(0, 0, 150), FVector(6.4, 4.4, 0.1), Zero, M.Dark);                 // надгусеничная полка
	for (int32 Side : { -1, 1 })
	{
		Part(Body, M.Cube, FVector(-10, Side * 224, 118), FVector(5.6, 0.08, 0.55), Zero, M.Paint); // бортовой экран
	}
	Part(Body, M.Cube, FVector(-10, 0, 185), FVector(4.0, 3.0, 0.6), Zero, M.Paint);              // рубка
	Part(Body, M.Cube, FVector(-270, 0, 175), FVector(1.2, 2.8, 0.4), Zero, M.Dark);              // моторный отсек
	Part(Body, M.Cube, FVector(-331, 0, 175), FVector(0.06, 2.4, 0.3), Zero, M.Steel);            // решётка радиатора
	for (int32 Side : { -1, 1 })
	{
		Part(Body, M.Cylinder, FVector(-290, Side * 95, 240), FVector(0.2, 0.2, 1.0), Zero, M.Dark); // выхлопные трубы
	}
	Exhausts = { FVector(-290, -95, 292), FVector(-290, 95, 292) };
	FxBack = 330;
	FxSide = 175;

	// Отвал: наклонный лист, нож снизу, щёки по краям, толкатели и гидроцилиндры
	Part(Body, M.Cube, FVector(440, 0, 85), FVector(0.3, 4.6, 1.5), FRotator(12, 0, 0), M.Rust);
	Part(Body, M.Cube, FVector(455, 0, 12), FVector(0.35, 4.7, 0.15), Zero, M.Dark);
	Part(Body, M.Cube, FVector(425, 0, 160), FVector(0.45, 4.6, 0.12), Zero, M.Steel);
	for (int32 Side : { -1, 1 })
	{
		Part(Body, M.Cube, FVector(405, Side * 235, 82), FVector(0.9, 0.1, 1.4), Zero, M.Rust);
		Part(Body, M.Cube, FVector(265, Side * 238, 62), FVector(3.3, 0.22, 0.28), FRotator(4, 0, 0), M.Dark);
		Part(Body, M.Cylinder, FVector(305, Side * 85, 165), FVector(0.16, 0.16, 2.35), FRotator(-102, 0, 0), M.Steel);
	}

	// Башня: коробка с экранами, корма-ниша, командирская башенка
	Turret->SetRelativeLocation(FVector(-20, 0, 215));
	Part(Turret, M.Cube, FVector(0, 0, 40), FVector(2.8, 2.4, 0.8), Zero, M.Armor);
	for (int32 Side : { -1, 1 })
	{
		Part(Turret, M.Cube, FVector(-10, Side * 125, 40), FVector(2.4, 0.1, 0.6), Zero, M.Paint);
	}
	Part(Turret, M.Cube, FVector(-185, 0, 45), FVector(1.0, 2.0, 0.6), Zero, M.Olive);
	Part(Turret, M.Cylinder, FVector(-50, -55, 95), FVector(0.7, 0.7, 0.3), Zero, M.Armor);
	Part(Turret, M.Cylinder, FVector(-50, -55, 113), FVector(0.6, 0.6, 0.06), Zero, M.Dark);
	Part(Turret, M.Cube, FVector(60, 75, 92), FVector(0.35, 0.25, 0.25), Zero, M.Dark);
	Part(Turret, M.Cylinder, FVector(-150, 80, 205), FVector(0.025, 0.025, 2.5), Zero, M.Dark);   // антенна

	// Пушка: маска, толстый ствол с эжектором и дульным тормозом
	Gun->SetRelativeLocation(FVector(150, 0, 40));
	Part(Gun, M.Cube, FVector(10, 0, 0), FVector(0.5, 1.2, 0.6), Zero, M.Armor);
	Part(Slide, M.Cylinder, FVector(230, 0, 0), FVector(0.3, 0.3, 4.2), AlongX, M.Armor);
	Part(Slide, M.Cylinder, FVector(240, 0, 0), FVector(0.42, 0.42, 0.6), AlongX, M.Armor);
	Part(Slide, M.Cylinder, FVector(440, 0, 0), FVector(0.44, 0.44, 0.45), AlongX, M.Dark);
	Muzzle->SetRelativeLocation(FVector(470, 0, 0));
	Sight->SetRelativeLocation(FVector(-60, 75, 52));
	Hatch->SetRelativeLocation(FVector(-50, -55, 175));

	AddFlag(Turret, FVector(-210, -70, 75), 180);
}

void ARTKrab::BuildHarpoon()
{
	// Торпедный катер ≈ 9 м: начало координат на киле, ватерлиния на 0,5 м.
	// Нос — кубик, повёрнутый на 45°: острый форштевень без новых моделей
	const FVehiclePaint M = LoadPaint(Team);
	const FRotator Zero = FRotator::ZeroRotator;
	const FRotator Diamond(0, 45, 0);

	// Корпус
	Part(Body, M.Cube, FVector(-80, 0, 20), FVector(7.6, 1.0, 0.4), Zero, M.Dark);              // киль
	Part(Body, M.Cube, FVector(300, 0, 20), FVector(0.7, 0.7, 0.4), Diamond, M.Dark);
	Part(Body, M.Cube, FVector(-80, 0, 82), FVector(7.6, 2.6, 1.15), Zero, M.Armor);            // борта
	Part(Body, M.Cube, FVector(300, 0, 82), FVector(1.84, 1.84, 1.15), Diamond, M.Paint);       // нос
	Part(Body, M.Cube, FVector(-80, 0, 50), FVector(7.64, 2.64, 0.14), Zero, M.Dark);           // полоса по ватерлинии
	Part(Body, M.Cube, FVector(300, 0, 50), FVector(1.86, 1.86, 0.14), Diamond, M.Dark);
	Part(Body, M.Cube, FVector(-80, 0, 142), FVector(7.4, 2.5, 0.06), Zero, M.Steel);           // палуба
	Part(Body, M.Cube, FVector(300, 0, 142), FVector(1.78, 1.78, 0.06), Diamond, M.Steel);

	// Рубка с окнами, мачта-флагшток, люк машинного отделения
	Part(Body, M.Cube, FVector(-130, 0, 195), FVector(2.2, 1.5, 1.0), Zero, M.Paint);
	Part(Body, M.Cube, FVector(-130, 0, 249), FVector(2.4, 1.7, 0.08), Zero, M.Dark);
	Part(Body, M.Cube, FVector(-19, 0, 220), FVector(0.04, 1.3, 0.22), Zero, M.Dark);
	for (int32 Side : { -1, 1 })
	{
		Part(Body, M.Cube, FVector(-130, Side * 76, 220), FVector(1.6, 0.04, 0.2), Zero, M.Dark);
	}
	Part(Body, M.Cube, FVector(-360, 0, 157), FVector(1.4, 1.6, 0.25), Zero, M.Olive);
	AddFlag(Body, FVector(-190, 0, 253), 220);

	// Торпедные аппараты по бортам рубки, крышки спереди
	for (int32 Side : { -1, 1 })
	{
		Part(Body, M.Cylinder, FVector(-20, Side * 100, 172), FVector(0.45, 0.45, 3.2), AlongX, M.Olive);
		Part(Body, M.Cylinder, FVector(143, Side * 100, 172), FVector(0.49, 0.49, 0.08), AlongX, M.Steel);
	}
	Exhausts = { FVector(-440, -50, 150), FVector(-440, 50, 150) };
	FxBack = 450;
	FxSide = 80;

	// Башенка на баке: тумба, щит, длинный тонкий ствол
	Turret->SetRelativeLocation(FVector(170, 0, 150));
	Part(Turret, M.Cylinder, FVector(0, 0, 20), FVector(1.3, 1.3, 0.4), Zero, M.Steel);
	Part(Turret, M.Cube, FVector(55, 0, 60), FVector(0.25, 1.1, 0.7), Zero, M.Paint);
	Gun->SetRelativeLocation(FVector(60, 0, 50));
	Part(Slide, M.Cube, FVector(-10, 0, 0), FVector(0.6, 0.35, 0.35), Zero, M.Dark);
	Part(Slide, M.Cylinder, FVector(130, 0, 0), FVector(0.16, 0.16, 2.6), AlongX, M.Armor);
	Muzzle->SetRelativeLocation(FVector(265, 0, 0));
	Sight->SetRelativeLocation(FVector(-20, 40, 40));
	Hatch->SetRelativeLocation(FVector(-60, 0, 150));
}

#undef LOCTEXT_NAMESPACE
