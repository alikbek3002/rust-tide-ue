#include "RTSave.h"
#include "Kismet/GameplayStatics.h"

namespace
{
	const TCHAR* const RTSaveSlot = TEXT("RustTide");
	constexpr int32 RTSaveUser = 0;
	/** Цена уровней брони 1, 2, 3. */
	constexpr int32 RTArmorCosts[URTSave::MaxArmorLevel] = { 150, 300, 500 };
}

URTSave* URTSave::Load()
{
	URTSave* Save = nullptr;
	if (UGameplayStatics::DoesSaveGameExist(RTSaveSlot, RTSaveUser))
	{
		Save = Cast<URTSave>(UGameplayStatics::LoadGameFromSlot(RTSaveSlot, RTSaveUser));
	}
	if (!Save)
	{
		Save = Cast<URTSave>(UGameplayStatics::CreateSaveGameObject(URTSave::StaticClass()));
	}
	if (!Save)
	{
		Save = NewObject<URTSave>();
	}
	// Защита от испорченного файла: значения в допустимых пределах
	Save->Scrap = FMath::Max(0, Save->Scrap);
	Save->ArmorLevel = FMath::Clamp(Save->ArmorLevel, 0, MaxArmorLevel);
	Save->LastVehicle = (uint8)FMath::Clamp((int32)Save->LastVehicle, 0, 2);
	return Save;
}

void URTSave::Store()
{
	UGameplayStatics::SaveGameToSlot(this, RTSaveSlot, RTSaveUser);
}

int32 URTSave::NextArmorCost() const
{
	return ArmorLevel < MaxArmorLevel ? RTArmorCosts[FMath::Clamp(ArmorLevel, 0, MaxArmorLevel - 1)] : 0;
}
