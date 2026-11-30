#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "RTBot.generated.h"

class ARTKrab;
class ARTMatch;
class ARTTide;
class ARTIsland;

/**
 * Мозг одной машины-бота. Не AIController: навигационной сетки нет, мир — формулы, поэтому всё просто.
 * Каждый кадр: выбрать цель для пушки → выбрать точку, куда ехать (у каждого типа машины своя привычка) →
 * повернуть к ней, объехав дома и опасную воду → записать Vehicle->Control. Машина сама едет в своём Tick.
 *
 * «Краб» — едет к ближайшему чужому маяку. «Бульдозер» — держит сушу, в прилив отступает на холм.
 * «Гарпун» — ходит по каналу, в прилив заплывает на затопленный маяк.
 */
UCLASS()
class RUSTTIDE_API ARTBot : public AActor
{
	GENERATED_BODY()

public:
	ARTBot();
	virtual void Tick(float DeltaSeconds) override;

	void Setup(ARTKrab* InVehicle, ARTMatch* InMatch);

private:
	UPROPERTY() TObjectPtr<ARTKrab> Vehicle;
	UPROPERTY() TObjectPtr<ARTMatch> Match;
	UPROPERTY() TObjectPtr<ARTTide> Tide;
	UPROPERTY() TObjectPtr<ARTIsland> Island;

	// ---- Пушка
	TWeakObjectPtr<ARTKrab> Enemy;  // по кому стреляем
	bool bEnemyVisible = false;
	double ThinkT = 0;              // до следующего выбора цели и точки, с
	/** Враги (команда 1) реагируют медленнее и мажут сильнее союзников. */
	double EnemyHandicap() const;
	double ReactionT = 0;           // «реакция»: сколько ещё ждать до выстрела, с
	FVector AimError = FVector::ZeroVector; // промах в см, меняется после каждого выстрела

	// ---- Езда
	FVector2D Goal = FVector2D::ZeroVector; // куда едем, м (x, z)
	double GoalStop = 4;            // ближе этого — стоим, м
	double MinDepth = 0;            // «Гарпун»: мельче — не идём, м
	int32 PatrolIndex = 0;
	int32 PatrolDir = 1;
	double StuckT = 0;              // сколько газуем без движения, с
	double ReverseT = 0;            // сколько ещё сдаём назад, с
	double ReverseSteer = 0;

	void ChooseEnemy();
	void ChooseGoal();
	void GoalCrab();
	void GoalBulldozer();
	void GoalHarpoon();
	void DriveToGoal(double Dt);
	void AimAndShoot(double Dt);

	/** Свободна ли точка (м): нет дома и вода подходит этой машине. */
	bool IsFree(double Px, double Pz) const;
	/** Уровень воды без волн, м. */
	double Level() const;
	/** Какой уровень будет скоро: если фаза кончается меньше чем через 20 с — уровень следующей. */
	double LevelSoon() const;
};
