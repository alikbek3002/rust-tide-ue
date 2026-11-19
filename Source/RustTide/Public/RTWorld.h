#pragma once

#include "CoreMinimal.h"

/**
 * Геометрия мира «Старый порт». Все формулы в метрах, как в браузерной версии:
 * x мира → X Unreal, z мира → Y Unreal, высота → Z. В сантиметры переводим через RT::M.
 */
namespace RT
{
	/** Метр в единицах Unreal. */
	constexpr double M = 100.0;

	constexpr double MapHalf = 120.0;  // рельеф занимает квадрат [-120, 120] м
	constexpr double MapLimit = 126.0; // дальше центра танк не уезжает

	/** Середина канала, который делит остров с севера на юг. */
	double ChannelX(double Z);

	/** Высота земли в метрах. Улицы на 0,5 м, холм на западе, гряда на востоке, канал −4,2 м, по краям море. */
	double GroundHeight(double X, double Z);

	/** 1 на асфальте, 0 во дворах. Дороги по сетке 22 м. */
	double Roadness(double X, double Z);

	/** Пятна грязи на бетоне. */
	double Blotch(double X, double Z);

	/** Высота волны. Та же формула стоит в материале воды (M_RT_Water). */
	double Wave(double X, double Z, double Time, double Amp);

	double SmoothStep(double A, double B, double X);

	/** Препятствие в плане. Танк проходит над ним, только если плывёт выше крыши. */
	struct FCollider
	{
		double MinX, MaxX, MinZ, MaxZ, Top;
	};

	/** Выталкивает круг радиуса R (м) из препятствий. true — было столкновение. */
	bool ResolveCollisions(double& X, double& Z, double Y, double R, const TArray<FCollider>& Colliders);

	bool InsideCollider(double X, double Y, double Z, const TArray<FCollider>& Colliders);

	/** Метры мира → точка Unreal (см). */
	inline FVector ToUE(double X, double Y, double Z) { return FVector(X * M, Z * M, Y * M); }
}
