#pragma once

#include "CoreMinimal.h"
#include "GameFramework/SaveGame.h"
#include "RTSave.generated.h"

/**
 * Сохранение на телефоне: лом, уровень брони, сколько боёв сыграно и выиграно, последняя машина.
 * Лежит в слоте «RustTide» (папка Saved/SaveGames). Пишет и читает только интерфейс (ARTHUD).
 */
UCLASS()
class RUSTTIDE_API URTSave : public USaveGame
{
	GENERATED_BODY()

public:
	static constexpr int32 MaxArmorLevel = 3;

	UPROPERTY() int32 Scrap = 0;
	UPROPERTY() int32 ArmorLevel = 0;
	UPROPERTY() int32 MatchesPlayed = 0;
	UPROPERTY() int32 Wins = 0;
	/** ERTVehicleType последней выбранной машины. */
	UPROPERTY() uint8 LastVehicle = 0;
	/** Адрес, к которому подключались в прошлый раз (игра по сети). */
	UPROPERTY() FString LastHost;

	// ---- Кампания
	/** Вступление уже показано (при первом запуске). */
	UPROPERTY() bool bIntroSeen = false;
	/** Сколько боёв кампании пройдено: открыт бой с этим номером (0–4); 5 — кампания пройдена. */
	UPROPERTY() int32 CampaignNext = 0;
	/** Выбор перед финалом: −1 ещё не выбран, 0 «Код Сухова», 1 «Сигнал Смотрителя». */
	UPROPERTY() int32 CampaignChoice = -1;
	/** Полученная концовка (= выбор, с которым выигран финал); −1 — ещё нет. */
	UPROPERTY() int32 CampaignEnding = -1;

	/** Прочитать сохранение; если его нет или оно битое — новое пустое. Никогда не nullptr. */
	static URTSave* Load();
	/** Записать на диск. */
	void Store();

	/** Цена следующего уровня брони в ломе; 0 — уже максимум. */
	int32 NextArmorCost() const;
};
