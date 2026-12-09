#include "RTBot.h"
#include "RTKrab.h"
#include "RTMatch.h"
#include "RTTide.h"
#include "RTIsland.h"
#include "RTWorld.h"
#include "Engine/World.h"

namespace
{
	constexpr double SightRange = 70;      // м: дальше бот врагов не замечает
	constexpr double ThinkEvery = 0.4;     // с: как часто выбирать цель и точку
	constexpr double HeavyMaxDepth = 0.8;  // «Бульдозер» глохнет с 1 м — глубже 0,8 м не заезжает
	constexpr double BoatDeepWater = 2.0;  // «Гарпун»: обычный запас под килем
	constexpr double BoatShallowOk = 1.2;  // «Гарпун»: так мелко — только ради затопленного маяка
	constexpr double ProbeNear = 6, ProbeFar = 12; // м: куда смотрим перед собой
	constexpr double Far = 1e9;

	// Куда «Бульдозер» отходит от прилива, кроме маяков: вершина северного холма (5,5 м) и западный склон (6,5 м)
	const FVector2D HighGround[] = { FVector2D(-12, -64), FVector2D(-62, 22) };
	// Точки патруля «Гарпуна» по каналу (z, м); x берём из RT::ChannelX
	const double PatrolZ[] = { -60, -30, 0, 28, 56 };
	constexpr int32 PatrolCount = (int32)UE_ARRAY_COUNT(PatrolZ);

	double Dist2D(double Ax, double Az, double Bx, double Bz)
	{
		return FMath::Sqrt(FMath::Square(Ax - Bx) + FMath::Square(Az - Bz));
	}

	/** Ближайший к P маяк, который подходит под условие Ok. INDEX_NONE — таких нет. */
	template <typename FOk>
	int32 NearestBeacon(const TArray<FRTBeacon>& List, const FVector& P, FOk Ok)
	{
		int32 Best = INDEX_NONE;
		double BestD = Far;
		for (int32 I = 0; I < List.Num(); ++I)
		{
			if (!Ok(List[I])) continue;
			const double D = Dist2D(P.X, P.Z, List[I].X, List[I].Z);
			if (D < BestD)
			{
				BestD = D;
				Best = I;
			}
		}
		return Best;
	}
}

ARTBot::ARTBot()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.TickGroup = TG_PrePhysics;
}

void ARTBot::Setup(ARTKrab* InVehicle, ARTMatch* InMatch)
{
	Vehicle = InVehicle;
	Match = InMatch;
	Tide = ARTTide::Get(this);
	Island = ARTIsland::Get(this);
	// Свои катера патрулируют с юга на север, чужие — с севера на юг
	const bool bSouth = Vehicle && Vehicle->Team == 0;
	PatrolIndex = bSouth ? PatrolCount - 1 : 0;
	PatrolDir = bSouth ? -1 : 1;
	ThinkT = FMath::FRand() * ThinkEvery; // боты думают в разные кадры
	// Машина должна ехать после того, как бот записал ей Control
	if (Vehicle) Vehicle->AddTickPrerequisiteActor(this);
}

double ARTBot::Level() const
{
	return Tide ? Tide->Level() : 0.0;
}

double ARTBot::LevelSoon() const
{
	if (!Tide) return 0.0;
	double L = Tide->Level();
	if (Tide->TimeLeft() < 20) L = FMath::Max(L, (double)Tide->NextPhase().Level);
	return L;
}

// ---------------------------------------------------------------- кадр

void ARTBot::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!Vehicle || !Match) return;
	if (!Tide) Tide = ARTTide::Get(this);
	if (!Island) Island = ARTIsland::Get(this);
	const double Dt = FMath::Min((double)DeltaSeconds, 0.1);

	// Вне боя и на подбитой машине — руки прочь
	if (Match->State != ERTMatchState::Playing || !Vehicle->bAlive)
	{
		Vehicle->Control.Throttle = 0;
		Vehicle->Control.Steer = 0;
		Vehicle->Control.bFire = false;
		Enemy.Reset();
		StuckT = ReverseT = 0;
		return;
	}

	ThinkT -= Dt;
	if (ThinkT <= 0)
	{
		ThinkT = ThinkEvery;
		ChooseEnemy();
		ChooseGoal();
	}
	DriveToGoal(Dt);
	AimAndShoot(Dt);
}

// ---------------------------------------------------------------- цель для пушки

void ARTBot::ChooseEnemy()
{
	// Ближайший живой враг в 70 м, которого не заслоняют дома, холмы и вода
	const ARTKrab* Old = Enemy.Get();
	ARTKrab* Best = nullptr;
	double BestD = SightRange;
	const FVector Eye = Vehicle->CenterUE() + FVector(0, 0, 0.8 * RT::M);
	for (ARTKrab* V : Match->Vehicles())
	{
		if (!V || V == Vehicle || !V->bAlive || V->Team == Vehicle->Team) continue;
		const FVector To = V->CenterUE() - Eye;
		const double D = To.Size() / RT::M;
		if (D >= BestD) continue;
		FVector HitUE;
		const double HitD = Vehicle->Raycast(Eye, To.GetSafeNormal(), D + 1, HitUE);
		// Луч сначала упёрся во что-то другое, не долетев до корпуса цели
		if (HitD >= 0 && HitD < D - V->Spec().Radius - 1) continue;
		Best = V;
		BestD = D;
	}
	Enemy = Best;
	bEnemyVisible = Best != nullptr;
	// Заметил новую цель — стреляет не сразу, а через «реакцию»
	if (Best && Best != Old) ReactionT = (1.2 + FMath::FRand() * 1.2) * EnemyHandicap();
}

// ---------------------------------------------------------------- куда ехать

void ARTBot::ChooseGoal()
{
	GoalStop = 4;
	MinDepth = 0;
	switch (Vehicle->Type)
	{
	case ERTVehicleType::Bulldozer: GoalBulldozer(); break;
	case ERTVehicleType::Harpoon: GoalHarpoon(); break;
	default: GoalCrab(); break;
	}
}

void ARTBot::GoalCrab()
{
	// «Краб» плавает, ему всё равно, суша или вода: едет к ближайшему чужому маяку
	const FVector P = Vehicle->PosRT();
	const int32 MyTeam = Vehicle->Team;
	int32 I = NearestBeacon(Match->Beacons, P, [MyTeam](const FRTBeacon& B) { return B.Owner != MyTeam; });
	if (I == INDEX_NONE)
	{
		// Все маяки наши — стережём тот, где захват слабее
		double Weakest = 2;
		for (int32 K = 0; K < Match->Beacons.Num(); ++K)
		{
			const double Mine = MyTeam == 0 ? Match->Beacons[K].Capture : -Match->Beacons[K].Capture;
			if (Mine < Weakest)
			{
				Weakest = Mine;
				I = K;
			}
		}
	}
	if (I != INDEX_NONE)
	{
		Goal = FVector2D(Match->Beacons[I].X, Match->Beacons[I].Z);
		GoalStop = Match->Beacons[I].Radius * 0.4;
	}
}

void ARTBot::GoalBulldozer()
{
	// «Бульдозер» в воде глохнет. Отлив — едет к чужому маяку на суше, прилив — на ближайшую высоту
	const FVector P = Vehicle->PosRT();
	const int32 MyTeam = Vehicle->Team;
	const double Water = LevelSoon();
	GoalStop = 5;

	if (Water > 0.5)
	{
		// Прилив пришёл или придёт через 20 с: место должно остаться сухим с запасом 1,2 м
		double BestD = Far;
		auto Try = [&](double Px, double Pz)
		{
			if (RT::GroundHeight(Px, Pz) - Water < 1.2) return;
			const double D = Dist2D(P.X, P.Z, Px, Pz);
			if (D < BestD)
			{
				BestD = D;
				Goal = FVector2D(Px, Pz);
			}
		};
		for (const FRTBeacon& B : Match->Beacons) Try(B.X, B.Z);
		for (const FVector2D& H : HighGround) Try(H.X, H.Y);
		if (BestD < Far) return;
	}
	else
	{
		const int32 I = NearestBeacon(Match->Beacons, P, [MyTeam](const FRTBeacon& B) { return B.Owner != MyTeam && !B.bFlooded; });
		if (I != INDEX_NONE)
		{
			Goal = FVector2D(Match->Beacons[I].X, Match->Beacons[I].Z);
			GoalStop = Match->Beacons[I].Radius * 0.4;
			return;
		}
	}

	// Делать нечего — держим самый высокий маяк (холм)
	int32 High = INDEX_NONE;
	double HighY = -Far;
	for (int32 K = 0; K < Match->Beacons.Num(); ++K)
	{
		const double H = RT::GroundHeight(Match->Beacons[K].X, Match->Beacons[K].Z);
		if (H > HighY)
		{
			HighY = H;
			High = K;
		}
	}
	if (High != INDEX_NONE)
	{
		Goal = FVector2D(Match->Beacons[High].X, Match->Beacons[High].Z);
		GoalStop = Match->Beacons[High].Radius * 0.4;
	}
}

void ARTBot::GoalHarpoon()
{
	// «Гарпун» живёт в канале. В прилив заплывает на затопленный маяк, к концу шторма возвращается
	const FVector P = Vehicle->PosRT();
	const int32 MyTeam = Vehicle->Team;
	const bool bTideLeaving = Tide && Tide->PhaseIndex() == Tide->Phases.Num() - 1 && Tide->TimeLeft() < 25;

	// 1. Затопленный чужой маяк
	if (!bTideLeaving)
	{
		const int32 I = NearestBeacon(Match->Beacons, P, [MyTeam](const FRTBeacon& B) { return B.bFlooded && B.Owner != MyTeam; });
		if (I != INDEX_NONE)
		{
			Goal = FVector2D(Match->Beacons[I].X, Match->Beacons[I].Z);
			GoalStop = Match->Beacons[I].Radius * 0.4;
			MinDepth = BoatShallowOk;
			return;
		}
	}
	MinDepth = BoatDeepWater;

	// 2. Чужой маяк на берегу, до которого круг захвата достаёт с глубокой воды канала
	double BestD = Far;
	for (const FRTBeacon& B : Match->Beacons)
	{
		if (B.Owner == MyTeam) continue;
		const double Cx = RT::ChannelX(B.Z);
		const double Wx = Cx + (B.X < Cx ? -4.5 : 4.5); // 4,5 м от середины канала — ещё глубоко
		if (Dist2D(Wx, B.Z, B.X, B.Z) > B.Radius - 1.5) continue;
		const double D = Dist2D(P.X, P.Z, Wx, B.Z);
		if (D < BestD)
		{
			BestD = D;
			Goal = FVector2D(Wx, B.Z);
			GoalStop = 1.5;
		}
	}
	if (BestD < Far) return;

	// 3. Патруль по каналу туда и обратно
	FVector2D W(RT::ChannelX(PatrolZ[PatrolIndex]) - 2, PatrolZ[PatrolIndex]);
	if (Dist2D(P.X, P.Z, W.X, W.Y) < 10)
	{
		if (PatrolIndex + PatrolDir < 0 || PatrolIndex + PatrolDir >= PatrolCount) PatrolDir = -PatrolDir;
		PatrolIndex += PatrolDir;
		W = FVector2D(RT::ChannelX(PatrolZ[PatrolIndex]) - 2, PatrolZ[PatrolIndex]);
	}
	Goal = W;
	GoalStop = 0;
}

bool ARTBot::IsFree(double Px, double Pz) const
{
	// Дальше 95 м от центра — открытое море, туда не нужно
	if (Px * Px + Pz * Pz > 95.0 * 95.0) return false;

	// Дома, контейнеры, машины под брезентом: коробки, раздутые на радиус машины
	if (Island)
	{
		const double R = Vehicle->Spec().Radius + 0.5;
		const double Y = Vehicle->PosRT().Y;
		for (const RT::FCollider& C : Island->Colliders)
		{
			if (Y > C.Top - 0.3) continue; // плывём выше крыши
			if (Px > C.MinX - R && Px < C.MaxX + R && Pz > C.MinZ - R && Pz < C.MaxZ + R) return false;
		}
	}

	// Вода: тяжёлому нельзя глубоко, катеру нельзя мелко. Волну учитываем запасом 0,25 м
	const double Depth = Level() - RT::GroundHeight(Px, Pz);
	switch (Vehicle->Type)
	{
	case ERTVehicleType::Bulldozer: return Depth + 0.25 <= HeavyMaxDepth;
	case ERTVehicleType::Harpoon: return Depth - 0.25 >= MinDepth;
	default: return true;
	}
}

void ARTBot::DriveToGoal(double Dt)
{
	FRTControl& C = Vehicle->Control;
	const FVector P = Vehicle->PosRT();

	// Застряли — сдаём назад с поворотом
	if (ReverseT > 0)
	{
		ReverseT -= Dt;
		C.Throttle = -1;
		C.Steer = ReverseSteer;
		return;
	}

	const double Dx = Goal.X - P.X;
	const double Dz = Goal.Y - P.Z;
	const double D = FMath::Sqrt(Dx * Dx + Dz * Dz);
	if (D < GoalStop)
	{
		C.Throttle = 0;
		C.Steer = 0;
		StuckT = 0;
		return;
	}

	// Перебираем направления: прямо на цель, потом всё круче в обе стороны. Берём первое свободное.
	// Свободное — когда точки в 6 и 12 м по этому направлению без домов и без опасной воды
	static const double OffsetsDeg[] = { 0, 25, -25, 50, -50, 80, -80, 120, -120 };
	const double ToGoal = FMath::Atan2(Dz, Dx);
	double Bearing = ToGoal; // всё занято — едем прямо, авось вытолкнет
	for (const double OffDeg : OffsetsDeg)
	{
		const double A = ToGoal + FMath::DegreesToRadians(OffDeg);
		const double Cs = FMath::Cos(A), Sn = FMath::Sin(A);
		const double Near = FMath::Min(ProbeNear, D);
		const double Ahead = FMath::Min(ProbeFar, D);
		if (IsFree(P.X + Cs * Near, P.Z + Sn * Near) && IsFree(P.X + Cs * Ahead, P.Z + Sn * Ahead))
		{
			Bearing = A;
			break;
		}
	}

	// Руль пропорционален углу до нужного курса; плюс — вправо, то есть курс растёт
	const double Diff = FMath::UnwindRadians(Bearing - Vehicle->HeadingRad());
	C.Steer = FMath::Clamp(Diff * 2.0, -1.0, 1.0);
	const double AbsDiff = FMath::Abs(Diff);
	C.Throttle = AbsDiff > 1.6 ? 0.15 : AbsDiff > 0.8 ? 0.5 : 1.0;
	if (D < 15) C.Throttle *= FMath::Max(0.35, D / 15); // к цели подъезжаем плавно

	// Газуем, а машина стоит 2 с — застряли
	if (C.Throttle > 0.4 && FMath::Abs(Vehicle->Speed) < 0.6 && Vehicle->CanMove()) StuckT += Dt;
	else StuckT = FMath::Max(0.0, StuckT - Dt);
	if (StuckT > 2)
	{
		StuckT = 0;
		ReverseT = 1.5;
		ReverseSteer = FMath::FRand() < 0.5f ? -1.0 : 1.0;
	}
}

// ---------------------------------------------------------------- стрельба

void ARTBot::AimAndShoot(double Dt)
{
	FRTControl& C = Vehicle->Control;
	C.bFire = false;
	ReactionT -= Dt;

	ARTKrab* E = Enemy.Get();
	if (!E || !E->bAlive)
	{
		// Цели нет — пушка смотрит по ходу
		const double H = Vehicle->HeadingRad();
		C.AimPointUE = Vehicle->CenterUE() + FVector(FMath::Cos(H), FMath::Sin(H), 0) * 40 * RT::M;
		return;
	}

	// Целимся в центр корпуса без упреждения, плюс случайный промах
	C.AimPointUE = E->CenterUE() + AimError;
	if (!bEnemyVisible || ReactionT > 0 || !Vehicle->CanShoot() || Vehicle->Reload > 0 || !Vehicle->bInRange) return;

	// Стреляем, только когда ствол довернулся до цели (по горизонтали в пределах 4°)
	const FVector Want = (C.AimPointUE - Vehicle->CenterUE()).GetSafeNormal2D();
	const FVector Have = Vehicle->MuzzleDir().GetSafeNormal2D();
	if (FVector::DotProduct(Want, Have) < FMath::Cos(FMath::DegreesToRadians(4.0))) return;
	C.bFire = true;

	// Следующий выстрел — с новым промахом (до 4 % дистанции) и короткой паузой
	const double Dist = FVector::Dist(E->CenterUE(), Vehicle->CenterUE()) / RT::M;
	AimError = FMath::VRand() * (FMath::FRand() * Dist * 0.07 * RT::M * EnemyHandicap());
	ReactionT = (0.6 + FMath::FRand() * 1.4) * EnemyHandicap();
}

double ARTBot::EnemyHandicap() const
{
	// По сети, когда за противника играют люди, форы нет
	if (Match && Match->bVersus) return 1.0;
	// Сила врагов задаёт бой: 1.2 в обычном, в кампании — своя (учебный бой легче, финал без форы)
	return Vehicle && Vehicle->Team == 1 ? (Match ? Match->FoeHandicap : 1.2) : 1.0;
}
