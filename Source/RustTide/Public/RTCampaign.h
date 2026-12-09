#pragma once

#include "CoreMinimal.h"
#include "RTKrab.h"

/**
 * Кампания «Последний цикл»: пять боёв с сюжетом (Docs/STORY.md).
 * Каждый бой кампании — обычный бой ARTMatch со своими настройками: машина, длина, цель, боты, длительность фаз воды.
 * До боя — брифинг, в бою — реплики по рации (по времени или по событию), после боя — продолжение истории.
 * Только одиночная игра: по сети кампания не запускается.
 *
 * Данные (тексты и настройки боёв) — в RTCampaignData.cpp. Ход боя — в ARTMatch, экраны — в ARTHUD.
 */

/** Цель боя кампании. */
enum class ERTGoal : uint8
{
	Score,      // больше очков к концу времени (или ScoreToWin досрочно) — как в обычном бою
	Crates,     // первым забрать GoalCount ящиков с грузом
	AllBeacons, // удержать все три маяка одновременно GoalCount секунд
};

/** Кто говорит. Имя и цвет — RTCampaign::SpeakerName / SpeakerColor. */
enum class ERTSpeaker : uint8
{
	Narrator, // текст автора, без имени
	Gvozd,    // Гвоздь, хозяйка Верфи — оранжевый
	Watcher,  // Смотритель — бирюзовый
	Sukhov,   // Комендант Сухов — красный
	Yorsh,    // Ёрш — жёлтый
	Malyok,   // Малёк (игрок) — почти не говорит; на всякий случай
};

/** Когда звучит реплика рации. */
enum class ERTCue : uint8
{
	Time,         // Arg — секунд с начала боя
	PhaseChange,  // Arg — номер новой фазы воды: 0 отлив, 1 прилив, 2 шторм
	BeaconOurs,   // мы захватили маяк (любой)
	BeaconTheirs, // враги захватили маяк
	Kill,         // игрок или союзник подбил врага
	Death,        // подбили игрока
	CrateOurs,    // наша команда забрала ящик
	CrateTheirs,  // враги забрали ящик
	AllBeacons,   // все три маяка наши одновременно
	Hold,         // все три маяка наши уже Arg секунд подряд (для цели AllBeacons)
};

/** Одна реплика. Choice: −1 — звучит всегда; 0 или 1 — только при этом выборе в финале. */
struct FRTLine
{
	ERTSpeaker Who = ERTSpeaker::Narrator;
	FText Text;
	int8 Choice = -1;
};

/** Реплика рации в бою. Каждая звучит не больше одного раза за бой. */
struct FRTCue
{
	ERTCue When = ERTCue::Time;
	float Arg = 0;
	FRTLine Line;
};

struct FRTMission
{
	FText Title;         // «Малая вода»
	FText Goal;          // одна строка на брифинге и в бою: «Забери 4 ящика раньше врагов»
	ERTVehicleType Vehicle = ERTVehicleType::Crab;
	bool bAnyVehicle = false;   // true — игрок выбирает машину сам (Vehicle — по умолчанию)
	float Length = 300;         // с
	float ScoreToWin = 700;     // досрочная победа по очкам (для любой цели)
	ERTGoal GoalType = ERTGoal::Score;
	int32 GoalCount = 0;        // Crates — сколько ящиков; AllBeacons — сколько секунд держать
	int32 Allies = 3;           // союзных ботов (0–3)
	int32 Foes = 3;             // вражеских ботов (1–4)
	float FoeHandicap = 1.2f;   // >1 — враги медленнее реагируют и чаще мажут (1.2 в обычном бою)
	/** Длительность фаз воды, с: отлив, прилив, шторм. Пусто — как в обычном бою (90, 120, 90). */
	TArray<float> Phases;
	/** Все три маяка наши — сразу начинается шторм («последний цикл» в 4-м бою). */
	bool bStormOnAllBeacons = false;
	TArray<FRTLine> Briefing;   // до боя
	TArray<FRTCue> Cues;        // в бою
	TArray<FRTLine> AfterWin;   // после победы
	TArray<FRTLine> AfterLose;  // после поражения или ничьей (бой можно переиграть)
};

namespace RTCampaign
{
	/** Пять боёв по порядку. Последний — финал с выбором. */
	const TArray<FRTMission>& Missions();
	/** Вступление при первом запуске: страницы, на каждой 1–3 строки. */
	const TArray<TArray<FRTLine>>& Intro();

	/** Выбор перед финалом. Index 0 — «Код Сухова», 1 — «Сигнал Смотрителя». */
	FText ChoiceTitle(int32 Index);
	/** Две-три строки под кнопкой выбора: что будет и чем заплатишь. */
	const TArray<FRTLine>& ChoiceText(int32 Index);
	/** Вопрос над кнопками выбора и кто его задаёт. */
	const TArray<FRTLine>& ChoiceQuestion();

	/** Концовка после победы в финале. Index = выбор. */
	FText EndingTitle(int32 Index);
	const TArray<FRTLine>& Ending(int32 Index);

	FText SpeakerName(ERTSpeaker Who);
	FLinearColor SpeakerColor(ERTSpeaker Who);
}
