#include "RTWorld.h"

namespace RT
{
	double SmoothStep(double A, double B, double X)
	{
		const double T = FMath::Clamp((X - A) / (B - A), 0.0, 1.0);
		return T * T * (3.0 - 2.0 * T);
	}

	double ChannelX(double Z)
	{
		return 18.0 + 7.0 * FMath::Sin(Z / 26.0);
	}

	double GroundHeight(double X, double Z)
	{
		const double West = 7.2 * FMath::Exp(-(FMath::Square(X + 62) + FMath::Square(Z - 8)) / (2 * 24 * 24));
		const double East = 8.4 * FMath::Exp(-FMath::Square(X - 66) / (2 * 13 * 13)) * SmoothStep(-90, -45, Z) * (1 - SmoothStep(45, 90, Z));
		const double North = 5.0 * FMath::Exp(-(FMath::Square(X + 12) + FMath::Square(Z + 64)) / (2 * 15 * 15));
		double H = 0.5 + FMath::Max3(West, East, North) + 0.12 * FMath::Sin(X * 0.31) * FMath::Cos(Z * 0.27);

		const double D = FMath::Abs(X - ChannelX(Z));
		H = FMath::Lerp(-4.2, H, SmoothStep(5, 11, D));

		const double R = FMath::Sqrt(X * X + Z * Z);
		return FMath::Lerp(H, -7.0, SmoothStep(84, 104, R));
	}

	double Roadness(double X, double Z)
	{
		const double Mx = FMath::Fmod(FMath::Fmod(X, 22.0) + 22.0, 22.0);
		const double Mz = FMath::Fmod(FMath::Fmod(Z, 22.0) + 22.0, 22.0);
		const double D = FMath::Min(FMath::Min(Mx, 22.0 - Mx), FMath::Min(Mz, 22.0 - Mz));
		return 1.0 - SmoothStep(3.0, 4.2, D);
	}

	double Blotch(double X, double Z)
	{
		return 0.5 + 0.25 * FMath::Sin(X * 0.13 + FMath::Sin(Z * 0.07) * 2) + 0.25 * FMath::Sin(Z * 0.11 - FMath::Cos(X * 0.05) * 2);
	}

	double Wave(double X, double Z, double Time, double Amp)
	{
		return Amp * (FMath::Sin(X * 0.18 + Time * 1.1) * 0.22 + FMath::Sin(Z * 0.23 - Time * 0.9) * 0.18 + FMath::Sin((X + Z) * 0.37 + Time * 1.7) * 0.08);
	}

	bool ResolveCollisions(double& X, double& Z, double Y, double R, const TArray<FCollider>& Colliders)
	{
		bool bHit = false;
		for (const FCollider& C : Colliders)
		{
			if (Y > C.Top - 0.3)
			{
				continue;
			}
			const double Nx = FMath::Clamp(X, C.MinX, C.MaxX);
			const double Nz = FMath::Clamp(Z, C.MinZ, C.MaxZ);
			const double Dx = X - Nx;
			const double Dz = Z - Nz;
			const double Dist = FMath::Sqrt(Dx * Dx + Dz * Dz);
			if (Dist >= R)
			{
				continue;
			}
			bHit = true;
			if (Dist > 1e-4)
			{
				X = Nx + Dx / Dist * R;
				Z = Nz + Dz / Dist * R;
			}
			else
			{
				// центр внутри коробки: выталкиваем по ближайшей стороне
				const double Push[4] = { X - C.MinX, C.MaxX - X, Z - C.MinZ, C.MaxZ - Z };
				int32 Best = 0;
				for (int32 I = 1; I < 4; ++I)
				{
					if (Push[I] < Push[Best]) Best = I;
				}
				if (Best == 0) X = C.MinX - R;
				else if (Best == 1) X = C.MaxX + R;
				else if (Best == 2) Z = C.MinZ - R;
				else Z = C.MaxZ + R;
			}
		}
		return bHit;
	}

	bool InsideCollider(double X, double Y, double Z, const TArray<FCollider>& Colliders)
	{
		for (const FCollider& C : Colliders)
		{
			if (Y < C.Top && X > C.MinX && X < C.MaxX && Z > C.MinZ && Z < C.MaxZ)
			{
				return true;
			}
		}
		return false;
	}
}
