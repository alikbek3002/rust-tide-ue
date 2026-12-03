#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Pawn.h"
#include "Engine/NetSerialization.h"
#include "RTKrab.generated.h"

class UCameraComponent;
class UStaticMeshComponent;
class UStaticMesh;
class UMaterialInterface;
class UMaterialInstanceDynamic;
class ARTTide;
class ARTIsland;
class ARTTarget;
struct FRTRunningGear;

UENUM()
enum class ERTTankState : uint8 { Land, Wade, Float, Stalled, Grounded };

UENUM()
enum class ERTView : uint8 { Third, First, Scope };

UENUM()
enum class ERTVehicleType : uint8 { Crab, Bulldozer, Harpoon };

/** Паспорт машины: ход, пушка, броня и поведение в воде. Метры, секунды, радианы. */
struct FRTVehicleSpec
{
	FText Name;
	double MaxSpeed = 11;              // м/с по суше (у катера — на глубокой воде)
	double ReverseSpeed = 4.5;
	double Accel = 7;
	double Brake = 14;
	double TurnRate = 1.15;            // рад/с
	double TurretRate = 1.3;           // рад/с
	double TurretArc = UE_DOUBLE_PI;   // насколько башня уходит от носа; π — круговая
	double Reload = 2.4;               // с
	double Damage = 40;                // прямое попадание; осколки — до половины
	double MaxHp = 100;
	double Radius = 2.4;               // круг столкновений и сфера попаданий
	double CenterY = 1.2;              // центр корпуса над днищем
	double Mass = 1;                   // тяжёлый расталкивает лёгкого

	// ---- Вода
	double WadeDepth = 0.45;           // глубже — вброд
	double WadeSpeed = 6.5;
	double FloatDepth = 0;             // глубже — всплывает (0 — не плавает)
	double FloatSpeed = 0;
	double FloatTurn = 0.65;           // доля поворота на плаву
	double Draft = 0.55;               // осадка на плаву
	bool bShootAfloat = true;
	double StallDepth = 0;             // глубже — двигатель глохнет (0 — не глохнет)
	double StallRecover = 0;           // мельче — заводится снова
	double GroundDepth = 0;            // мельче — на мели (только катер)
	double FullDepth = 0;              // с этой глубины катер идёт полным ходом
};

/** Чем машина управляется в этом кадре. Игроку заполняет ввод, боту — внешний класс до Tick. */
struct FRTControl
{
	double Throttle = 0;               // −1…1
	double Steer = 0;                  // −1…1, плюс — вправо
	FVector AimPointUE = FVector::ZeroVector;
	bool bFire = false;
};

/**
 * Снимок движения машины для сети: где она, куда едет и куда целится.
 * Кто считает машину сам (свой игрок или сервер за бота), тот рассылает снимок; остальные по нему доводят свою копию.
 */
USTRUCT()
struct FRTNetMove
{
	GENERATED_BODY()
	UPROPERTY() float X = 0;        // м
	UPROPERTY() float Z = 0;        // м
	UPROPERTY() float Heading = 0;  // радианы
	UPROPERTY() float Speed = 0;    // м/с
	UPROPERTY() float Throttle = 0;
	UPROPERTY() float Steer = 0;
	UPROPERTY() FVector_NetQuantize Aim = FVector::ZeroVector;
	/** Номер последней перестановки сервером (возрождение, буксир): сервер не слушает снимки со старым номером. */
	UPROPERTY() uint8 Seq = 0;
};

/** Экранные кнопки для телефона. Прямоугольники считаются от размера экрана, их рисует HUD. */
struct FRTTouchLayout
{
	FBox2D Fire, Scope, View, Skip;
	float StickRadius = 70.f;
	static FRTTouchLayout For(const FVector2D& Viewport);
};

/**
 * Боевая машина. Имя класса историческое: начиналось с «Краба», теперь это любая из трёх машин —
 * «Краб» (лёгкий танк-амфибия), «Бульдозер» (тяжёлый танк) и «Гарпун» (торпедный катер).
 * Движение, наводка и баллистика — в метрах, как в браузерной версии; на сцену переводится через RT::M.
 * Игроком управляет ввод и камера, ботом — поле Control. Модель собирается в InitVehicle из частей «Краба» и простых фигур.
 */
UCLASS()
class RUSTTIDE_API ARTKrab : public APawn
{
	GENERATED_BODY()

public:
	ARTKrab();

	virtual void Tick(float DeltaSeconds) override;
	virtual void BeginPlay() override;
	virtual void PossessedBy(AController* NewController) override;
	virtual void UnPossessed() override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	// ---- Машина
	/** Тип и команда. Сразу после спавна (до или после BeginPlay): паспорт, здоровье и модель. Без вызова — «Краб» команды 0. */
	void InitVehicle(ERTVehicleType InType, int32 InTeam);
	static const FRTVehicleSpec& Spec(ERTVehicleType InType);
	const FRTVehicleSpec& Spec() const { return Spec(Type); }

	ERTVehicleType Type = ERTVehicleType::Crab;
	int32 Team = 0;                    // 0 — команда игрока, 1 — противник
	UPROPERTY(Replicated) double Hp = 100;
	/** Множитель прочности (броня с верфи: 1,2 за уровень). Ставить до InitVehicle или Respawn. */
	UPROPERTY(Replicated) double HpBonus = 1;
	double MaxHp() const { return Spec().MaxHp * HpBonus; }
	UPROPERTY(ReplicatedUsing = OnRep_Alive) bool bAlive = true;
	/** Сидит ли в машине игрок ЭТОГО устройства. Иначе камера и ввод выключены, а Control пишет бот или сеть. */
	bool bPlayerControlled = false;
	/** В машине человек (свой или подключившийся по сети), а не бот. Ставит сервер. */
	UPROPERTY(Replicated) bool bHuman = false;
	FRTControl Control;

	// ---- Сеть
	/** Тип и команда для копий на других устройствах: по ним копия собирает модель. */
	UPROPERTY(ReplicatedUsing = OnRep_Vehicle) uint8 NetType = 0;
	UPROPERTY(ReplicatedUsing = OnRep_Vehicle) uint8 NetTeam = 0;
	UPROPERTY(ReplicatedUsing = OnRep_Move) FRTNetMove Move;
	/** Личный счёт игрока за бой. Считает сервер, читает интерфейс. */
	UPROPERTY(Replicated) int32 StatKills = 0;
	UPROPERTY(Replicated) int32 StatDeaths = 0;
	UPROPERTY(Replicated) int32 StatBeacons = 0;
	UPROPERTY(Replicated) int32 StatCrates = 0;
	/** > 0, пока машина ждёт возрождения, с. */
	UPROPERTY(Replicated) float RespawnIn = 0;
	/** Что игрок выбрал на верфи. Знает сервер: по этому он собирает машину в начале боя. */
	ERTVehicleType WantType = ERTVehicleType::Crab;
	/** Сервер уже записал машину в бой (команда, место на базе). */
	bool bAdopted = false;
	int32 HumanIndex = 0;
	/** Выбор с верфи: на сервере ставится сразу, с подключившегося телефона уходит на сервер. */
	void SetLoadout(ERTVehicleType InType, int32 ArmorLevel);
	/** Сообщение игроку этой машины («Попадание», «По нам попали»): своему — сразу, чужому — по сети. */
	void Notify(const FText& Msg, bool bHit);
	/** Машина игрока этого устройства (или nullptr). */
	static ARTKrab* Local(const UObject* WorldContext);

	UFUNCTION(Server, Reliable) void ServerLoadout(uint8 InType, uint8 ArmorLevel);
	UFUNCTION(Server, Unreliable) void ServerMove(const FRTNetMove& In);
	UFUNCTION(Server, Reliable) void ServerShot(const FVector_NetQuantize& Pos, const FVector_NetQuantizeNormal& Dir);
	UFUNCTION(NetMulticast, Reliable) void MulticastShot(const FVector_NetQuantize& Pos, const FVector_NetQuantizeNormal& Dir);
	UFUNCTION(Client, Reliable) void ClientPlace(uint8 Seq, float InX, float InZ, float HeadingRad, bool bResetLook);
	UFUNCTION(Client, Reliable) void ClientNotify(const FString& Msg, bool bHit);
	UFUNCTION(Client, Reliable) void ClientFeed(const FString& Msg, bool bGood);
	UFUNCTION() void OnRep_Alive();
	UFUNCTION() void OnRep_Vehicle();
	UFUNCTION() void OnRep_Move();

	void ApplyDamage(double Amount, ARTKrab* From);
	/** Вернуть в бой: полное здоровье, точка (м) и курс (градусы). */
	void Respawn(double InX, double InZ, double HeadingDeg);

	DECLARE_MULTICAST_DELEGATE_TwoParams(FRTDied, ARTKrab* /*Victim*/, ARTKrab* /*Killer*/);
	FRTDied OnDied;

	/** Позиция в метрах: (x, высота, z). */
	FVector PosRT() const { return FVector(X, Y, Z); }
	double HeadingRad() const { return Heading; }
	/** Центр корпуса, Unreal: сюда целятся и отсюда считают попадания. */
	FVector CenterUE() const;
	/** Куда сейчас смотрит ствол (единичный вектор, Unreal). Боту — понять, довернулась ли башня. */
	FVector MuzzleDir() const;
	bool CanMove() const;
	bool CanShoot() const;

	/** Снаряд в точке P попал в живую машину (кроме Ignore)? */
	static ARTKrab* HitTest(UWorld* World, const FVector& P, const ARTKrab* Ignore);
	/** Разрыв в At: Direct получает полный урон, остальные — осколки. From не задевает. true — кого-то задело. */
	static bool ApplyExplosion(UWorld* World, const FVector& At, ARTKrab* Direct, ARTKrab* From, double Damage, int32& OutKilled);

	/** Луч до первого препятствия: дом, мишень, чужая машина, земля или вода. Дистанция в метрах или −1. */
	double Raycast(const FVector& OriginUE, const FVector& Dir, double MaxDist, FVector& OutUE) const;
	/** Пересчитать ImpactUE и ImpactDist по текущему положению ствола. */
	void PredictImpact();

	// ---- Состояние для интерфейса
	ERTTankState State = ERTTankState::Land;
	ERTView View = ERTView::Third;
	double Speed = 0;   // м/с
	double Depth = 0;   // глубина воды под машиной, м
	double StalledFor = 0; // с, сколько машина стоит заглохшей (считает ARTMatch, потом вызывает буксир)
	double Reload = 0;  // с до готовности
	double Spread = 0;  // радианы разброса
	bool bInRange = true;
	int32 ScopeZoomIndex = 0;
	bool bTouchMode = false;
	bool bStarted = false;
	/** Куда упадёт снаряд без разброса, и путь до этой точки. */
	FVector ImpactUE = FVector::ZeroVector;
	double ImpactDist = 0;
	double AimDist = 0;
	/** Пальцы на экране: центр стика и текущая точка (для отрисовки). */
	TOptional<FVector2D> StickOrigin;
	FVector2D StickPoint = FVector2D::ZeroVector;

	float ScopeZoom() const;
	double ReloadTime() const;

	/** Сообщения для HUD: «Попадание», «На плаву пушка не стреляет». */
	DECLARE_MULTICAST_DELEGATE_TwoParams(FRTMessage, const FText&, bool /*bHitMark*/);
	FRTMessage OnMessage;

	void SetView(ERTView NewView);

	void Fire();
	/** Для автосъёмки и отладки: поставить машину и взгляд (метры, градусы). */
	/** Буксир: переставить заглохшую машину на сухое место. Прочность и перезарядка не меняются. */
	void Tow(double InX, double InZ);
	void DebugPlace(double InX, double InZ, double HeadingDeg, double LookYawDeg, double LookPitchDeg, ERTView InView);
	void Start();
	/** Тряска камеры от взрыва рядом. */
	void AddShake(const FVector& At);

private:
	// ---- Каркас (создаётся в конструкторе, одинаковый у всех машин)
	UPROPERTY(VisibleAnywhere) TObjectPtr<USceneComponent> Root;
	UPROPERTY(VisibleAnywhere) TObjectPtr<USceneComponent> Body;
	UPROPERTY(VisibleAnywhere) TObjectPtr<USceneComponent> Turret;
	UPROPERTY(VisibleAnywhere) TObjectPtr<USceneComponent> Gun;
	UPROPERTY(VisibleAnywhere) TObjectPtr<USceneComponent> Slide;   // откат ствола
	UPROPERTY(VisibleAnywhere) TObjectPtr<USceneComponent> Muzzle;
	UPROPERTY(VisibleAnywhere) TObjectPtr<USceneComponent> Sight;
	UPROPERTY(VisibleAnywhere) TObjectPtr<USceneComponent> Hatch;
	UPROPERTY(VisibleAnywhere) TObjectPtr<UCameraComponent> Camera;

	// ---- Модель (собирается в InitVehicle)
	UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> Parts;
	UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> WheelsL;
	UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> WheelsR;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> TrackMatL;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> TrackMatR;
	TArray<FVector> Exhausts;  // в координатах корпуса
	double TrackHalf = 1.38;   // м от оси до середины гусеницы
	double WheelRadius = 0.37; // м
	double TrackStretch = 1;   // растяжение ленты вдоль корпуса
	double FxBack = 280, FxSide = 140; // откуда летит пыль и пена, см
	bool bBuilt = false;

	UPROPERTY() TObjectPtr<ARTTide> Tide;
	UPROPERTY() TObjectPtr<ARTIsland> Island;

	// ---- Физика в метрах
	double X = 0, Y = 0, Z = 0; // Y — высота
	double Heading = 0;         // радианы, вперёд = (cos, sin) в (x, z)
	double YawRate = 0;
	double Accel = 0;
	double TurretLocal = 0;     // радианы относительно корпуса
	double GunLocal = 0;
	double TurretSpin = 0;
	double Recoil = 0;
	double PitchSway = 0, PitchVel = 0, RollSway = 0, RollVel = 0;
	double TrackOffL = 0, TrackOffR = 0;
	FQuat TiltQuat = FQuat::Identity;
	double BurnT = 0;           // сколько ещё горит подбитая машина

	// ---- Камера
	double LookYaw = 0, LookPitch = StartPitch;
	static constexpr double StartPitch = -0.035; // прицел по умолчанию смотрит почти в горизонт, а не в асфальт перед машиной
	double CamDist = 12, CamDistSmooth = 12;
	double Shake = 0;
	double FxTimer = 0;
	double BlockedMsgT = 0;

	// ---- Сеть: куда доводить копию чужой машины
	double NetX = 0, NetZ = 0, NetHeading = 0, NetSpeed = 0;
	double NetAge = 0;          // с после последнего снимка
	bool bNetHave = false;      // снимок уже приходил
	bool bNetSnap = true;       // поставить копию сразу в точку снимка, без доводки
	double NetSendT = 0;        // до следующей отправки своего снимка на сервер, с
	uint8 PlaceSeq = 0;
	int32 SeqMisses = 0;        // сервер: сколько снимков подряд пришло со старым номером перестановки
	double NetLogT = 0;         // сервер: до следующей строки в журнал, с
	int32 SentType = -1, SentArmor = -1;
	FRTNetMove MakeMove() const;
	void AcceptMove();
	void NetFollow(float Dt);
	/** После перестановки на сервере: обновить снимок и сообщить телефону хозяина машины. */
	void PushPlace(bool bResetLook);
	void ShowDeath();

	// ---- Ввод
	int32 StickFinger = -1, LookFinger = -1, FireFinger = -1;
	FVector2D LookLast = FVector2D::ZeroVector;
	bool TouchWasDown[5] = {};

	void UpdateControlMode();
	void ReadInput(float Dt);
	void UpdateState();
	void Settle();
	void Drive(float Dt);
	void Aim(float Dt, const FVector& AimPointUE);
	void UpdateCamera(float Dt);
	void UpdateFx(float Dt);
	void UpdateWreck(float Dt);
	FVector AheadUE() const;
	TArray<ARTTarget*> Targets() const;
	/** Живые машины на поле, кроме этой. */
	TArray<ARTKrab*> Others() const;
	double WaterY(double Px, double Pz) const;
	double SurfaceY(double Px, double Pz) const;

	// ---- Сборка модели
	void BuildVisual();
	void BuildCrab();
	void BuildBulldozer();
	void BuildHarpoon();
	void BuildRunningGear(const FRTRunningGear& G);
	void AddFlag(USceneComponent* Parent, const FVector& Base, double Height);
	UStaticMeshComponent* Part(USceneComponent* Parent, UStaticMesh* Mesh, const FVector& Loc = FVector::ZeroVector,
		const FVector& Scale = FVector::OneVector, const FRotator& Rot = FRotator::ZeroRotator, UMaterialInterface* Material = nullptr);
};
