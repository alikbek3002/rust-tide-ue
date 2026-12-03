#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RTKrab.h"
#include "RTIsland.h"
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

	static ARTMatch* Get(const UObject* WorldContext);

	/** Места, где остров не ставит дома и мусор: базы и маяки. Зовётся до постройки острова. */
	static void Clearings(TArray<FRTClearing>& Out);

	// ---- Состояние (читает интерфейс)
	ERTMatchState State = ERTMatchState::Shipyard;
	static constexpr double MatchLength = 300;  // с
	static constexpr double ScoreToWin = 500;   // очков: досрочная победа только при полном перевесе; обычно решает таймер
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
	static constexpr double KillPoints = 10;  // очков команде за подбитого врага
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
	bool bPlayerParked = false;
	/** Что сейчас горит на маяке (0 ничей, 1 игрок, 2 враги, 3 мигает при захвате), чтобы не менять материал каждый кадр. */
	TArray<int32> BeaconLook;
	double BlinkT = 0;
	/** Краски фонаря и флага: ничей, игрок, враги, мигание. */
	UPROPERTY() TArray<TObjectPtr<UMaterialInterface>> LookMats;

	void ResetMatch();
	void ParkPlayer();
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
	void Finish();
	void HandleDeath(ARTKrab* Victim, ARTKrab* Killer);
};
