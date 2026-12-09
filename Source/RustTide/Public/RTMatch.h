#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RTKrab.h"
#include "RTIsland.h"
#include "RTCampaign.h"
#include "RTMatch.generated.h"

class ARTBot;
class UStaticMeshComponent;
class UMaterialInterface;

/** Экраны игры: верфь (выбор машины) → бой → итог → снова верфь. */
UENUM()
enum class ERTMatchState : uint8 { Shipyard, Playing, Finished };

/** Маяк: кто стоит рядом один — тот захватывает; захваченный маяк приносит очки своей команде. */
struct FRTBeacon
{
	FText Name;
	double X = 0, Z = 0;      // м
	double Radius = 12;       // м, зона захвата
	int32 Owner = -1;         // −1 ничей, 0 игрок, 1 враги
	double Capture = 0;       // −1 (враги) … +1 (игрок); при ±1 меняется Owner
	bool bLowGround = false;  // стоит в низине: в прилив уходит под воду, тогда захватить можно только с воды
	bool bFlooded = false;    // сейчас под водой
};

/** Состояние боя для подключившихся телефонов: сервер считает бой и несколько раз в секунду присылает этот снимок. */
USTRUCT()
struct FRTMatchNet
{
	GENERATED_BODY()
	UPROPERTY() uint8 State = 0;
	UPROPERTY() float TimeLeft = 0;
	UPROPERTY() float Score0 = 0;
	UPROPERTY() float Score1 = 0;
	UPROPERTY() int8 Winner = -1;
	UPROPERTY() TArray<int8> BeaconOwner;
	UPROPERTY() TArray<float> BeaconCapture;
	UPROPERTY() TArray<FVector2D> CratePos;
	UPROPERTY() uint8 CrateMask = 0;
};

/** Ящик с грузом. Три штуки появляются с каждой фазой воды там, где сейчас интереснее всего: кто доехал первым — тому очки. */
struct FRTCrate
{
	double X = 0, Z = 0; // м
	bool bActive = false;
};

/**
 * Режим «Прилив»: три маяка, боты, счёт и таймер на 5 минут.
 * Один актёр на уровень. Интерфейс (HUD и меню) только читает его поля и зовёт StartMatch / ReturnToShipyard.
 */
UCLASS()
class RUSTTIDE_API ARTMatch : public AActor
{
	GENERATED_BODY()

public:
	ARTMatch();
	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	// ---- Сеть
	UPROPERTY(ReplicatedUsing = OnRep_Net) FRTMatchNet Net;
	UFUNCTION() void OnRep_Net();
	/** Строка в ленту событий на всех устройствах: каждой команде свой текст. Skip1 и Skip2 её не видят (им ушло личное сообщение). */
	UFUNCTION(NetMulticast, Reliable) void MulticastSay(const FString& ForTeam0, bool bGood0, const FString& ForTeam1, bool bGood1, ARTKrab* Skip1, ARTKrab* Skip2);
	/** В бою люди есть в обеих командах: тогда форы у ботов нет. */
	bool bVersus = false;
	/** Сколько людей сейчас в игре (для меню). */
	int32 HumanCount() const;

	static ARTMatch* Get(const UObject* WorldContext);

	/** Места, где остров не ставит дома и мусор: базы и маяки. Зовётся до постройки острова. */
	static void Clearings(TArray<FRTClearing>& Out);

	// ---- Состояние (читает интерфейс)
	ERTMatchState State = ERTMatchState::Shipyard;
	static constexpr double MatchLength = 300;  // с, обычный бой
	static constexpr double ScoreToWin = 700;   // очков: досрочная победа только при полном перевесе; обычно решает таймер
	/** Длина и порог очков этого боя: в кампании свои, в обычном бою — MatchLength и ScoreToWin. */
	double Length = MatchLength;
	double WinScore = ScoreToWin;
	double TimeLeft = MatchLength;
	double Score[2] = { 0, 0 };
	int32 Winner = -1;                          // после боя: 0 игрок, 1 враги, −1 ничья
	TArray<FRTBeacon> Beacons;
	int32 Kills = 0;
	int32 Deaths = 0;
	int32 BeaconsCaptured = 0;
	/** Ящики с грузом этой фазы и сколько из них забрал сам игрок. */
	TArray<FRTCrate> Crates;
	int32 CratesTaken = 0;
	static constexpr int32 CratesPerPhase = 3;
	static constexpr double CratePoints = 25; // очков команде за ящик
	static constexpr double KillPoints = 5;   // очков команде за подбитого врага (боты подбивают друг друга часто: при 10 бой кончался за 3 минуты)
	/** Лом за бой: считается в конце (очки, уничтоженные враги, маяки, победа). */
	int32 ScrapEarned = 0;
	/** > 0, пока игрок ждёт возрождения, с. */
	double PlayerRespawnIn = 0;
	ERTVehicleType PlayerType = ERTVehicleType::Crab;

	// ---- Улучшение из верфи: ставит меню перед StartMatch
	/** Уровень брони игрока (0–3): +20 % прочности за уровень. */
	int32 PlayerArmorLevel = 0;

	// ---- Команды от меню
	void StartMatch(ERTVehicleType InPlayerType);
	void ReturnToShipyard();

	// ---- Кампания (только одиночная игра)
	/** Начать бой кампании номер Index (0–4). InChoice — выбор перед финалом (0 или 1), для остальных боёв −1. */
	void StartCampaign(int32 Index, int32 InChoice, ERTVehicleType InPlayerType);
	/** Номер боя кампании, который идёт или только что закончился; −1 — обычный бой. */
	int32 Mission = -1;
	/** Выбор в финале: −1 нет, 0 «Код Сухова», 1 «Сигнал Смотрителя». */
	int32 Choice = -1;
	const FRTMission* CurrentMission() const;
	/** Прогресс цели для экрана: сколько ящиков у команды (цель Crates) или сколько секунд подряд держим все маяки (AllBeacons). */
	int32 GoalCrates[2] = { 0, 0 };
	double HoldAll = 0;
	/** Реплика рации в бою кампании (звучит один раз). Интерфейс показывает её с именем и цветом говорящего. */
	DECLARE_MULTICAST_DELEGATE_OneParam(FRTRadio, const FRTLine&);
	FRTRadio OnRadio;
	/** Только для проверки (-RTDebug, клавиши 9 и 8): сразу закончить бой победой (0) или поражением (1). */
	void DebugFinish(int32 InWinner) { if (HasAuthority() && State == ERTMatchState::Playing) Finish(InWinner); }
	/** Сила вражеских ботов: >1 — медленнее реагируют и чаще мажут. Читает ARTBot. */
	double FoeHandicap = 1.2;

	// ---- События для интерфейса и звука
	DECLARE_MULTICAST_DELEGATE_OneParam(FRTMatchState, ERTMatchState);
	FRTMatchState OnStateChanged;
	/** Короткое сообщение на экран: «Маяк Причал захвачен», «Враг уничтожен». bGood — в пользу игрока. */
	DECLARE_MULTICAST_DELEGATE_TwoParams(FRTMatchEvent, const FText&, bool /*bGood*/);
	FRTMatchEvent OnEvent;

	ARTKrab* Player() const;
	const TArray<TObjectPtr<ARTKrab>>& Vehicles() const { return AllVehicles; }
	/** С, через сколько буксир вытащит заглохшую машину на сухое место. */
	static constexpr double TowDelay = 5;

	/** База команды (0 игрок, 1 враги): точка в метрах и курс в градусах. Можно звать до BeginPlay. */
	static double BaseX(int32 InTeam);
	static double BaseZ(int32 InTeam);
	static double BaseHeading(int32 InTeam);

protected:
	virtual void BeginPlay() override;

private:
	/** Сколько ждать возрождения, с. */
	static constexpr double RespawnDelay = 6;
	static constexpr double EnemyRespawnDelay = 7;  // враги возвращаются в бой дольше: фора игроку
	/** Сервер без экрана (-RTAutoStart): сам начинает бой, когда кто-то подключился, и сам возвращает на верфь. */
	bool bAutoStart = false;
	double AutoT = 0;
	/** Занятые места на базе: [команда][0 танки, 1 катера]. */
	int32 SlotCount[2][2] = { { 0, 0 }, { 0, 0 } };
	int32 TakeSlot(ERTVehicleType InType, int32 InTeam);
	void Humans(TArray<ARTKrab*>& Out) const;
	/** Новые игроки (свой и подключившиеся): команда и место. */
	void AdoptHumans();
	void Park(ARTKrab* V);
	void EnterBattle(ARTKrab* V);
	void Say(const FText& ForTeam0, bool bGood0, const FText& ForTeam1, bool bGood1, ARTKrab* Skip1 = nullptr, ARTKrab* Skip2 = nullptr);
	void SayAll(const FText& Message, bool bGood) { Say(Message, bGood, Message, bGood); }
	void SayTo(ARTKrab* V, const FText& Message, bool bGood);
	void PushNet();
	void PullNet();
	/** Личные цифры игрока этого устройства (счёт, лом) — из его машины. */
	void UpdateLocalView();
	void UpdateCrateVisuals();
	/** Что сейчас горит на маяке (0 ничей, 1 игрок, 2 враги, 3 мигает при захвате), чтобы не менять материал каждый кадр. */
	TArray<int32> BeaconLook;
	double BlinkT = 0;
	/** Краски фонаря и флага: ничей, игрок, враги, мигание. */
	UPROPERTY() TArray<TObjectPtr<UMaterialInterface>> LookMats;

	void ResetMatch();
	void UpdateBeaconVisuals(double Dt);
	ARTKrab* SpawnVehicle(ERTVehicleType InType, int32 InTeam, int32 Slot);
	/** Где возродиться этой машине: (x, z, курс в градусах). Slot разводит машины одной команды. */
	FVector SpawnPoint(const ARTKrab* V, int32 Slot) const;
	TMap<TWeakObjectPtr<ARTKrab>, int32> Slots;

	UPROPERTY() TArray<TObjectPtr<ARTKrab>> AllVehicles; // игрок и боты
	UPROPERTY() TArray<TObjectPtr<ARTBot>> Bots;
	UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> BeaconMeshes;
	TMap<TWeakObjectPtr<ARTKrab>, double> RespawnTimers;

	void BuildBeacons();
	UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> CrateMeshes; // на ящик: короб и светящийся шест
	int32 CratePhase = -1; // для какой фазы воды уже разложены ящики
	void BuildCrates();
	/** Раскладывает ящики под фазу: отлив — на сухих улицах, прилив и шторм — на воде (дотянутся только плавающие). */
	void SpawnCrates(int32 Phase);
	void UpdateCrates(double Dt);
	void SpawnBots();
	void ClearBots();
	void UpdateBeacons(double Dt);
	void UpdateRespawns(double Dt);
	/** Заглохший в воде «Бульдозер» через TowDelay секунд переезжает на ближайшее сухое место. */
	void UpdateTows(double Dt);
	/** Конец боя. Forced: 0 или 1 — победитель по цели кампании, −1 ничья; −2 — по очкам. */
	void Finish(int32 Forced = -2);
	/** Общий старт боя: обычного (Mission = −1) и кампании. */
	void BeginMatch(ERTVehicleType InPlayerType);
	// ---- Кампания: ход боя
	int32 CuePhase = 0;          // последняя фаза воды, о которой уже сказали
	double Elapsed = 0;          // с с начала боя
	TArray<bool> CueDone;        // какие реплики уже прозвучали
	bool bAllWas = false;        // в прошлом кадре все маяки были наши
	/** Произошло событие: проверить реплики, которые на него ждут. */
	void Cue(ERTCue When, double Arg = 0);
	void UpdateCampaign(double Dt);
	/** Длительности фаз воды обычного боя: возвращаем их после кампании. */
	TArray<float> DefaultPhases;
	void ApplyPhases(const TArray<float>& Durations);
	void HandleDeath(ARTKrab* Victim, ARTKrab* Killer);
};
