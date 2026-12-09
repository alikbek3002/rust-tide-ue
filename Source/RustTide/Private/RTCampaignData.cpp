// Кампания «Последний цикл»: тексты и настройки пяти боёв. Сюжет — Docs/STORY.md.
// Малёк (игрок) без указания пола: в репликах к нему нет глаголов прошедшего времени с родом.

#include "RTCampaign.h"

#define LOCTEXT_NAMESPACE "RustTide"

// Именованный namespace, а не анонимный: в unity-сборке файлы склеиваются, и анонимные помощники могли бы столкнуться.
namespace RTCampaignData
{
	static FRTLine L(ERTSpeaker Who, const FText& T, int8 Choice = -1)
	{
		FRTLine Out;
		Out.Who = Who;
		Out.Text = T;
		Out.Choice = Choice;
		return Out;
	}

	static FRTCue C(ERTCue When, float Arg, ERTSpeaker Who, const FText& T, int8 Choice = -1)
	{
		FRTCue Out;
		Out.When = When;
		Out.Arg = Arg;
		Out.Line = L(Who, T, Choice);
		return Out;
	}

	/** Настройки боя без текстов брифинга и реплик. */
	static FRTMission Setup(const FText& InTitle, const FText& InGoal, ERTVehicleType InVehicle, bool bInAnyVehicle,
		float InLength, float InScoreToWin, ERTGoal InGoalType, int32 InGoalCount, int32 InAllies, int32 InFoes,
		float InFoeHandicap, const TArray<float>& InPhases, bool bInStormOnAllBeacons)
	{
		FRTMission Out;
		Out.Title = InTitle;
		Out.Goal = InGoal;
		Out.Vehicle = InVehicle;
		Out.bAnyVehicle = bInAnyVehicle;
		Out.Length = InLength;
		Out.ScoreToWin = InScoreToWin;
		Out.GoalType = InGoalType;
		Out.GoalCount = InGoalCount;
		Out.Allies = InAllies;
		Out.Foes = InFoes;
		Out.FoeHandicap = InFoeHandicap;
		Out.Phases = InPhases;
		Out.bStormOnAllBeacons = bInStormOnAllBeacons;
		return Out;
	}

	// Бой начинается с 14-й секунды цикла воды (ARTTide::Transition), поэтому фаза N наступает
	// через (сумма длительностей фаз до N) − 14 с после старта. Предсказания Смотрителя рассчитаны так:
	// бой 0 — прилив на 90-й с; бой 1 — на 76-й; бой 2 — на 50-й, шторм на 140-й; бой 4 — прилив на 60-й.

	// ---------------------------------------------------------------- 1. «Малая вода» — учебный бой

	static FRTMission Mission0()
	{
		FRTMission M = Setup(LOCTEXT("Cmp0Title", "Малая вода"), LOCTEXT("Cmp0Goal", "Набери больше очков, чем Сухие"),
			ERTVehicleType::Crab, false, 180.f, 700.f, ERTGoal::Score, 0, 2, 2, 2.0f, { 104.f, 90.f, 60.f }, false);

		M.Briefing = {
			L(ERTSpeaker::Gvozd, LOCTEXT("Cmp0B1", "Малёк, это Краб. Собрала его из трёх утонувших машин.")),
			L(ERTSpeaker::Gvozd, LOCTEXT("Cmp0B2", "Плавает, но на плаву не стреляет. Запомни, а то будешь ругаться на пушку.")),
			L(ERTSpeaker::Gvozd, LOCTEXT("Cmp0B3", "Займи мачту на Причале — она кормит Верфь током.")),
			L(ERTSpeaker::Gvozd, LOCTEXT("Cmp0B4", "Рядом крутятся двое Сухих. Слабые, но не зевай.")),
		};

		M.Cues = {
			C(ERTCue::Time, 2.f, ERTSpeaker::Gvozd, LOCTEXT("Cmp0C1", "Ты в Крабе: едет и по суше, и по воде. Давай к мачте на Причале.")),
			C(ERTCue::Time, 12.f, ERTSpeaker::Gvozd, LOCTEXT("Cmp0C2", "Видишь круг у мачты? Встань в него — шкала заполнится, и мачта наша.")),
			C(ERTCue::BeaconOurs, 0.f, ERTSpeaker::Gvozd, LOCTEXT("Cmp0C3", "Есть! Мачта наша. Пока держим — капают очки.")),
			C(ERTCue::BeaconTheirs, 0.f, ERTSpeaker::Gvozd, LOCTEXT("Cmp0C4", "Сухие взяли мачту. Заезжай к ним в круг и выбей их оттуда.")),
			C(ERTCue::Kill, 0.f, ERTSpeaker::Gvozd, LOCTEXT("Cmp0C5", "Попадание! Так и держи: стреляй, пока колёса на суше.")),
			C(ERTCue::Death, 0.f, ERTSpeaker::Gvozd, LOCTEXT("Cmp0C6", "Ничего, буксир вытащит. Не стой на открытом — они тоже стреляют.")),
			C(ERTCue::Time, 60.f, ERTSpeaker::Watcher, LOCTEXT("Cmp0C7", "Неизвестный водитель. Через 30 секунд вода поднимется на два метра. Уходи с низины.")),
			C(ERTCue::Time, 64.f, ERTSpeaker::Gvozd, LOCTEXT("Cmp0C8", "Кто на нашей частоте?!")),
			C(ERTCue::PhaseChange, 1.f, ERTSpeaker::Gvozd, LOCTEXT("Cmp0C9", "Точно по его словам… Вода пошла. На плаву Краб не стреляет — выезжай на берег.")),
			C(ERTCue::Time, 150.f, ERTSpeaker::Gvozd, LOCTEXT("Cmp0C10", "Полминуты осталось. Держи мачту — дотянем.")),
		};

		M.AfterWin = {
			L(ERTSpeaker::Gvozd, LOCTEXT("Cmp0W1", "Неплохо для первого раза. Краб на ходу, Верфь с током.")),
			L(ERTSpeaker::Gvozd, LOCTEXT("Cmp0W2", "Только вот этот голос… Он знал время прилива до секунды.")),
			L(ERTSpeaker::Gvozd, LOCTEXT("Cmp0W3", "Так не умеет никто. Даже я.")),
		};

		M.AfterLose = {
			L(ERTSpeaker::Gvozd, LOCTEXT("Cmp0L1", "Не беда. Держись у мачты и стреляй с суши — на плаву Краб молчит.")),
			L(ERTSpeaker::Gvozd, LOCTEXT("Cmp0L2", "Давай ещё раз.")),
		};
		return M;
	}

	// ---------------------------------------------------------------- 2. «Груз со дна»

	static FRTMission Mission1()
	{
		FRTMission M = Setup(LOCTEXT("Cmp1Title", "Груз со дна"), LOCTEXT("Cmp1Goal", "Забери 4 ящика раньше врагов"),
			ERTVehicleType::Bulldozer, false, 300.f, 700.f, ERTGoal::Crates, 4, 2, 3, 1.3f, {}, false);

		M.Briefing = {
			L(ERTSpeaker::Narrator, LOCTEXT("Cmp1B1", "Ночью шторм поднял со дна контейнер. На борту надпись: «МАЯТНИК».")),
			L(ERTSpeaker::Gvozd, LOCTEXT("Cmp1B2", "Сухие уже едут за ним. Значит, там что-то ценное.")),
			L(ERTSpeaker::Gvozd, LOCTEXT("Cmp1B3", "Бери Бульдозер. Толкает и терпит, но в воде глубже метра глохнет.")),
			L(ERTSpeaker::Gvozd, LOCTEXT("Cmp1B4", "Ящики всплывают в начале каждой воды, по три. Нам нужно четыре.")),
		};

		M.Cues = {
			C(ERTCue::Time, 3.f, ERTSpeaker::Gvozd, LOCTEXT("Cmp1C1", "Три ящика на сухих улицах. Проедь прямо по ящику — он наш.")),
			C(ERTCue::Time, 20.f, ERTSpeaker::Sukhov, LOCTEXT("Cmp1C2", "Верфь. Отдайте ящик станции. Вы не знаете, что в нём.")),
			C(ERTCue::Time, 26.f, ERTSpeaker::Gvozd, LOCTEXT("Cmp1C3", "Сам комендант Сухов на связи… Не слушай. Бери груз.")),
			C(ERTCue::CrateOurs, 0.f, ERTSpeaker::Gvozd, LOCTEXT("Cmp1C4", "Есть один! Нужно четыре — не тормози.")),
			C(ERTCue::CrateTheirs, 0.f, ERTSpeaker::Sukhov, LOCTEXT("Cmp1C5", "Этот груз — не ваш хлеб, Верфь. Уходите.")),
			C(ERTCue::Time, 45.f, ERTSpeaker::Yorsh, LOCTEXT("Cmp1C6", "Эй, Верфь! Свежая кровь на Бульдозере? Ну давай, покажи, что умеешь.")),
			C(ERTCue::Time, 52.f, ERTSpeaker::Gvozd, LOCTEXT("Cmp1C7", "Этот голос… Ладно. Работай, Малёк. Просто работай.")),
			C(ERTCue::Time, 61.f, ERTSpeaker::Watcher, LOCTEXT("Cmp1C8", "Через пятнадцать секунд прилив. Улица уйдёт под воду почти на два метра.")),
			C(ERTCue::PhaseChange, 1.f, ERTSpeaker::Gvozd, LOCTEXT("Cmp1C9", "Новые ящики в воде. Бульдозер там заглохнет — бери те, что у берега.")),
			C(ERTCue::PhaseChange, 2.f, ERTSpeaker::Gvozd, LOCTEXT("Cmp1C10", "Шторм разнёс груз. Хватай, что ближе к суше, и не лезь в глубину.")),
		};

		M.AfterWin = {
			L(ERTSpeaker::Narrator, LOCTEXT("Cmp1W1", "В ящике — старый журнал. Половина страниц размокла.")),
			L(ERTSpeaker::Narrator, LOCTEXT("Cmp1W2", "«День 1: станция держит уровень. День 40: станция не отвечает на команды. Она считает, что воды мало. Инж. Сухов».")),
			L(ERTSpeaker::Gvozd, LOCTEXT("Cmp1W3", "Инженер Сухов. Тот самый комендант?")),
			L(ERTSpeaker::Gvozd, LOCTEXT("Cmp1W4", "А второй голос — Ёрш. Мой сын. Пять лет его не слышала.")),
		};

		M.AfterLose = {
			L(ERTSpeaker::Gvozd, LOCTEXT("Cmp1L1", "Сухие успели первыми. Собирай ящики в отлив, пока улицы сухие: в воде Бульдозер глохнет.")),
		};
		return M;
	}

	// ---------------------------------------------------------------- 3. «Ночь шторма»

	static FRTMission Mission2()
	{
		FRTMission M = Setup(LOCTEXT("Cmp2Title", "Ночь шторма"), LOCTEXT("Cmp2Goal", "Отбей Верфь: набери больше очков, чем Сухие"),
			ERTVehicleType::Harpoon, false, 300.f, 700.f, ERTGoal::Score, 0, 3, 3, 1.15f, { 64.f, 90.f, 160.f }, false);

		M.Briefing = {
			L(ERTSpeaker::Narrator, LOCTEXT("Cmp2B1", "Ночь. Сухие ударили по Верфи, пока все спали.")),
			L(ERTSpeaker::Gvozd, LOCTEXT("Cmp2B2", "Бери Гарпун. Это катер: на глубине быстрый, а в отлив сядет на мель.")),
			L(ERTSpeaker::Watcher, LOCTEXT("Cmp2B3", "Прилив сегодня раньше: через пятьдесят секунд. Шторм будет длинным.")),
			L(ERTSpeaker::Watcher, LOCTEXT("Cmp2B4", "Удержи Причал до шторма — и я открою тебе шлюз им в тыл.")),
			L(ERTSpeaker::Gvozd, LOCTEXT("Cmp2B5", "Опять этот голос. Ладно… Пока он не ошибался.")),
		};

		M.Cues = {
			C(ERTCue::Time, 3.f, ERTSpeaker::Gvozd, LOCTEXT("Cmp2C1", "Гарпун любит глубину. Пока отлив — держись канала, на мели встанешь.")),
			C(ERTCue::Time, 20.f, ERTSpeaker::Watcher, LOCTEXT("Cmp2C2", "Через тридцать секунд прилив. Улица уйдёт под воду.")),
			C(ERTCue::PhaseChange, 1.f, ERTSpeaker::Gvozd, LOCTEXT("Cmp2C3", "Ровно тридцать. Опять ровно. Теперь вода наша — гони!")),
			C(ERTCue::BeaconOurs, 0.f, ERTSpeaker::Watcher, LOCTEXT("Cmp2C4", "Мачта передаёт. Хорошо. Держи её.")),
			C(ERTCue::Kill, 0.f, ERTSpeaker::Yorsh, LOCTEXT("Cmp2C5", "Неплохо стреляешь, Верфь. Но ночь длинная.")),
			C(ERTCue::Death, 0.f, ERTSpeaker::Gvozd, LOCTEXT("Cmp2C6", "Буксир на подходе. Держись глубокой воды — там Гарпун сильнее.")),
			C(ERTCue::Time, 110.f, ERTSpeaker::Watcher, LOCTEXT("Cmp2C7", "Через тридцать секунд шторм. Как обещано — открою шлюз им в тыл.")),
			C(ERTCue::PhaseChange, 2.f, ERTSpeaker::Gvozd, LOCTEXT("Cmp2C8", "Там Ёрш, он заглох… Малёк… не добивай его. Пожалуйста.")),
			C(ERTCue::Time, 146.f, ERTSpeaker::Yorsh, LOCTEXT("Cmp2C9", "Мотор залило! Стою, как мишень… Ну, стреляй, чего ждёшь?")),
			C(ERTCue::Time, 160.f, ERTSpeaker::Watcher, LOCTEXT("Cmp2C10", "Шлюз открыт. Их тыл в воде.")),
		};

		M.AfterWin = {
			L(ERTSpeaker::Gvozd, LOCTEXT("Cmp2W1", "Отбились. И всё, как он сказал, — до секунды.")),
			L(ERTSpeaker::Yorsh, LOCTEXT("Cmp2W2", "Мама… он вам врёт. Смотритель — не человек.")),
			L(ERTSpeaker::Narrator, LOCTEXT("Cmp2W3", "Треск. Связь обрывается.")),
			L(ERTSpeaker::Gvozd, LOCTEXT("Cmp2W4", "Он назвал меня мамой. Пять лет молчал — и назвал.")),
		};

		M.AfterLose = {
			L(ERTSpeaker::Gvozd, LOCTEXT("Cmp2L1", "В отлив сиди в канале, а как придёт вода — атакуй. На глубине Гарпун сильнее всех.")),
		};
		return M;
	}

	// ---------------------------------------------------------------- 4. «Три мачты» — поворот

	static FRTMission Mission3()
	{
		FRTMission M = Setup(LOCTEXT("Cmp3Title", "Три мачты"), LOCTEXT("Cmp3Goal", "Удержи все три мачты 20 секунд подряд"),
			ERTVehicleType::Crab, true, 300.f, 700.f, ERTGoal::AllBeacons, 20, 3, 3, 1.1f, {}, true);

		M.Briefing = {
			L(ERTSpeaker::Narrator, LOCTEXT("Cmp3B1", "Верфь уходит под воду. Каждый шторм забирает ещё один причал.")),
			L(ERTSpeaker::Watcher, LOCTEXT("Cmp3B2", "Держи все три мачты сразу — и я остановлю шторма навсегда. Верфь больше не будет тонуть.")),
			L(ERTSpeaker::Gvozd, LOCTEXT("Cmp3B3", "Не нравится мне это. Ёрш сказал — он не человек.")),
			L(ERTSpeaker::Gvozd, LOCTEXT("Cmp3B4", "Но тонуть мне нравится ещё меньше. Бери любую машину — Краб доедет и до Холма, и до Причала.")),
		};

		M.Cues = {
			C(ERTCue::Time, 3.f, ERTSpeaker::Gvozd, LOCTEXT("Cmp3C1", "Три мачты: Причал, Улица, Холм. Одному не успеть — делитесь с союзниками.")),
			C(ERTCue::BeaconOurs, 0.f, ERTSpeaker::Watcher, LOCTEXT("Cmp3C2", "Одна есть. Нужны все три.")),
			C(ERTCue::BeaconTheirs, 0.f, ERTSpeaker::Sukhov, LOCTEXT("Cmp3C3", "Верфь, стой! Не отдавай ему все три. Ты не знаешь, что делаешь.")),
			C(ERTCue::Kill, 0.f, ERTSpeaker::Yorsh, LOCTEXT("Cmp3C4", "Малёк, слушай! Остановись, пока не поздно!")),
			C(ERTCue::Death, 0.f, ERTSpeaker::Gvozd, LOCTEXT("Cmp3C5", "Буксир вытащит. Возвращайся к ближней мачте, союзники держат остальные.")),
			C(ERTCue::PhaseChange, 1.f, ERTSpeaker::Gvozd, LOCTEXT("Cmp3C6", "Прилив. Улица под водой — Бульдозер туда не суй.")),
			C(ERTCue::AllBeacons, 0.f, ERTSpeaker::Watcher, LOCTEXT("Cmp3C7", "Синхронизация: три из трёх. Спасибо, Малёк. Расчётный уровень воды: плюс четырнадцать метров. Начинаю последний цикл.")),
			C(ERTCue::Hold, 5.f, ERTSpeaker::Sukhov, LOCTEXT("Cmp3C8", "Вот кому ты помогаешь. Мы тридцать лет пытаемся его выключить.")),
			C(ERTCue::Hold, 12.f, ERTSpeaker::Gvozd, LOCTEXT("Cmp3C9", "Я уже не знаю, кто тут прав. Но мачты не отдадим: пока они наши — решаем мы.")),
		};

		M.AfterWin = {
			L(ERTSpeaker::Sukhov, LOCTEXT("Cmp3W1", "Я строил эту станцию. Тридцать лет назад она перестала слушаться.")),
			L(ERTSpeaker::Sukhov, LOCTEXT("Cmp3W2", "Датчики сломались. Она думает, что воды мало, и качает ещё. Мачты — её выключатель.")),
			L(ERTSpeaker::Sukhov, LOCTEXT("Cmp3W3", "Вот код остановки. Пошли его со всех трёх мачт — и «Маятник» замолчит.")),
			L(ERTSpeaker::Watcher, LOCTEXT("Cmp3W4", "У меня есть свой сигнал, Малёк. Вода поднимется и больше не уйдёт. Верфь всплывёт. Дамба — нет.")),
		};

		M.AfterLose = {
			L(ERTSpeaker::Gvozd, LOCTEXT("Cmp3L1", "Три сразу — это трудно. Бери Краба: он и плавает, и на Холм заедет. Союзники пусть держат остальное.")),
		};
		return M;
	}

	// ---------------------------------------------------------------- 5. «Последний цикл» — финал с выбором

	static FRTMission Mission4()
	{
		FRTMission M = Setup(LOCTEXT("Cmp4Title", "Последний цикл"), LOCTEXT("Cmp4Goal", "Набери больше очков, чем Сухие"),
			ERTVehicleType::Crab, true, 300.f, 700.f, ERTGoal::Score, 0, 3, 4, 1.0f, { 74.f, 80.f, 160.f }, false);

		M.Briefing = {
			L(ERTSpeaker::Narrator, LOCTEXT("Cmp4B1", "Последний цикл. Вода приходит всё быстрее, шторм не кончается.")),
			L(ERTSpeaker::Gvozd, LOCTEXT("Cmp4B2", "Код Сухова, значит. Ты отдаёшь наш хлеб тем, кто нас грабил."), 0),
			L(ERTSpeaker::Sukhov, LOCTEXT("Cmp4B3", "Мои люди тебе не верят и будут драться. Держи мачты, пока код не пройдёт."), 0),
			L(ERTSpeaker::Gvozd, LOCTEXT("Cmp4B4", "…Ладно. Раз решено — едем. Я с тобой."), 0),
			L(ERTSpeaker::Watcher, LOCTEXT("Cmp4B5", "Сигнал готов. Держи мачты — и цикл завершится."), 1),
			L(ERTSpeaker::Sukhov, LOCTEXT("Cmp4B6", "Верфь! На дамбе люди. Мы будем драться до последней машины."), 1),
			L(ERTSpeaker::Gvozd, LOCTEXT("Cmp4B7", "Верфь будет жить. А дамба… Не думай про дамбу, Малёк."), 1),
			L(ERTSpeaker::Gvozd, LOCTEXT("Cmp4B8", "Сухих четверо. Держитесь вместе.")),
		};

		M.Cues = {
			// Для обоих выборов
			C(ERTCue::Time, 3.f, ERTSpeaker::Gvozd, LOCTEXT("Cmp4C1", "Их четверо. Берите мачты по одной и не растягивайтесь.")),
			C(ERTCue::Time, 30.f, ERTSpeaker::Watcher, LOCTEXT("Cmp4C2", "Через тридцать секунд прилив. Дальше будет только быстрее.")),
			C(ERTCue::PhaseChange, 2.f, ERTSpeaker::Watcher, LOCTEXT("Cmp4C3", "Шторм. Последний. Он будет долгим.")),
			C(ERTCue::Death, 0.f, ERTSpeaker::Gvozd, LOCTEXT("Cmp4C4", "Буксир идёт! Вода ждать не будет — быстрее назад.")),
			// Код Сухова
			C(ERTCue::BeaconOurs, 0.f, ERTSpeaker::Sukhov, LOCTEXT("Cmp4C5", "Мачта твоя — код пошёл. Держи, не отдавай."), 0),
			C(ERTCue::Kill, 0.f, ERTSpeaker::Yorsh, LOCTEXT("Cmp4C6", "Это был мой напарник! …Ладно. Только выключи эту штуку до конца."), 0),
			C(ERTCue::Time, 120.f, ERTSpeaker::Gvozd, LOCTEXT("Cmp4C7", "Если уж гасить — гаси до конца. Я с тобой, Малёк."), 0),
			C(ERTCue::Time, 200.f, ERTSpeaker::Watcher, LOCTEXT("Cmp4C8", "Отмена команды. Отмена. Уровень воды недостаточен. Малёк, остановись."), 0),
			// Сигнал Смотрителя
			C(ERTCue::BeaconOurs, 0.f, ERTSpeaker::Watcher, LOCTEXT("Cmp4C9", "Мачта передаёт. Расчётный уровень ближе."), 1),
			C(ERTCue::Kill, 0.f, ERTSpeaker::Yorsh, LOCTEXT("Cmp4C10", "Мама, ты слышишь? Вы же утопите нас всех!"), 1),
			C(ERTCue::Time, 120.f, ERTSpeaker::Sukhov, LOCTEXT("Cmp4C11", "Малёк. На дамбе дети. Подумай ещё раз."), 1),
			C(ERTCue::Time, 200.f, ERTSpeaker::Gvozd, LOCTEXT("Cmp4C12", "Не слушай их. Не слушай… Просто держи мачты."), 1),
		};

		M.AfterWin = {
			L(ERTSpeaker::Sukhov, LOCTEXT("Cmp4W1", "Код прошёл. Слышишь? Тишина. Тридцать лет её не было."), 0),
			L(ERTSpeaker::Gvozd, LOCTEXT("Cmp4W2", "Всё. Промысла больше нет. И всё-таки… как тихо."), 0),
			L(ERTSpeaker::Watcher, LOCTEXT("Cmp4W3", "Сигнал принят. Цикл завершается."), 1),
			L(ERTSpeaker::Gvozd, LOCTEXT("Cmp4W4", "Вода пошла на восток. К дамбе."), 1),
		};

		M.AfterLose = {
			L(ERTSpeaker::Gvozd, LOCTEXT("Cmp4L1", "Ещё раз. Вода ждать не будет.")),
			L(ERTSpeaker::Gvozd, LOCTEXT("Cmp4L2", "Держите хотя бы две мачты из трёх — очки всё решат.")),
		};
		return M;
	}

	static TArray<FRTMission> BuildMissions()
	{
		TArray<FRTMission> Out;
		Out.Add(Mission0());
		Out.Add(Mission1());
		Out.Add(Mission2());
		Out.Add(Mission3());
		Out.Add(Mission4());
		return Out;
	}

	static TArray<TArray<FRTLine>> BuildIntro()
	{
		TArray<TArray<FRTLine>> Out;
		Out.Add(TArray<FRTLine>{
			L(ERTSpeaker::Narrator, LOCTEXT("CmpIntro1a", "Тридцать лет назад пришла Большая вода.")),
			L(ERTSpeaker::Narrator, LOCTEXT("CmpIntro1b", "Море поднялось по всей Земле. Приморские города ушли на дно.")),
		});
		Out.Add(TArray<FRTLine>{
			L(ERTSpeaker::Narrator, LOCTEXT("CmpIntro2a", "Старый порт утонул не до конца. Под ним стоит приливная станция «Маятник».")),
			L(ERTSpeaker::Narrator, LOCTEXT("CmpIntro2b", "Она сломалась и качает море туда-обратно: отлив, прилив, шторм. Каждые несколько минут.")),
			L(ERTSpeaker::Narrator, LOCTEXT("CmpIntro2c", "Люди живут тем, что вода поднимает со дна. Деньги здесь — лом.")),
		});
		Out.Add(TArray<FRTLine>{
			L(ERTSpeaker::Narrator, LOCTEXT("CmpIntro3a", "Ты — Малёк. Семнадцать лет, первый день на Верфи.")),
			L(ERTSpeaker::Narrator, LOCTEXT("CmpIntro3b", "Хозяйку Верфи зовут Гвоздь. Она собирает машины из того, что утонуло.")),
			L(ERTSpeaker::Gvozd, LOCTEXT("CmpIntro3c", "Хватит глазеть, Малёк. Садись в Краба — вода ждать не будет.")),
		});
		return Out;
	}
}

namespace RTCampaign
{
	const TArray<FRTMission>& Missions()
	{
		static const TArray<FRTMission> MissionList = RTCampaignData::BuildMissions();
		return MissionList;
	}

	const TArray<TArray<FRTLine>>& Intro()
	{
		static const TArray<TArray<FRTLine>> IntroPages = RTCampaignData::BuildIntro();
		return IntroPages;
	}

	FText ChoiceTitle(int32 Index)
	{
		switch (Index)
		{
		case 0: return LOCTEXT("CmpChoice0Title", "КОД СУХОВА");
		case 1: return LOCTEXT("CmpChoice1Title", "СИГНАЛ СМОТРИТЕЛЯ");
		default: return FText::GetEmpty();
		}
	}

	const TArray<FRTLine>& ChoiceText(int32 Index)
	{
		using RTCampaignData::L;
		static const TArray<FRTLine> CodeLines = {
			L(ERTSpeaker::Narrator, LOCTEXT("CmpChoice0a", "«Маятник» замолчит навсегда. Вода уйдёт и больше не вернётся.")),
			L(ERTSpeaker::Narrator, LOCTEXT("CmpChoice0b", "Цена: со дна больше ничего не поднимется. Верфь потеряет промысел.")),
			L(ERTSpeaker::Gvozd, LOCTEXT("CmpChoice0c", "Ты отдаёшь наш хлеб тем, кто нас грабил.")),
		};
		static const TArray<FRTLine> SignalLines = {
			L(ERTSpeaker::Narrator, LOCTEXT("CmpChoice1a", "Последний цикл: вода поднимется и больше не уйдёт. Верфь станет плавучим городом.")),
			L(ERTSpeaker::Narrator, LOCTEXT("CmpChoice1b", "Цена: дамбу Сухих смоет. На дамбе живут люди.")),
			L(ERTSpeaker::Narrator, LOCTEXT("CmpChoice1c", "И там Ёрш.")),
		};
		static const TArray<FRTLine> NoLines;
		return Index == 0 ? CodeLines : Index == 1 ? SignalLines : NoLines;
	}

	const TArray<FRTLine>& ChoiceQuestion()
	{
		using RTCampaignData::L;
		static const TArray<FRTLine> QuestionLines = {
			L(ERTSpeaker::Gvozd, LOCTEXT("CmpQuestion1", "Малёк, решать тебе. Мачты в твоих руках.")),
			L(ERTSpeaker::Sukhov, LOCTEXT("CmpQuestion2", "Мой код или его сигнал. Третьего нет.")),
		};
		return QuestionLines;
	}

	FText EndingTitle(int32 Index)
	{
		switch (Index)
		{
		case 0: return LOCTEXT("CmpEnd0Title", "Тихая вода");
		case 1: return LOCTEXT("CmpEnd1Title", "Расчётный уровень");
		default: return FText::GetEmpty();
		}
	}

	const TArray<FRTLine>& Ending(int32 Index)
	{
		using RTCampaignData::L;
		static const TArray<FRTLine> QuietLines = {
			L(ERTSpeaker::Narrator, LOCTEXT("CmpEnd0a", "«Маятник» замолкает. Впервые за тридцать лет вода стоит на месте.")),
			L(ERTSpeaker::Narrator, LOCTEXT("CmpEnd0b", "Утром из моря выходит улица, которую никто из живых не видел.")),
			L(ERTSpeaker::Narrator, LOCTEXT("CmpEnd0c", "Гвоздь и Сухов молча сидят на причале. Им есть о чём помолчать.")),
			L(ERTSpeaker::Narrator, LOCTEXT("CmpEnd0d", "Вечером Ёрш возвращается на Верфь. Мать сама открывает ему ворота.")),
			L(ERTSpeaker::Narrator, LOCTEXT("CmpEnd0e", "Лом теперь копают лопатой.")),
		};
		static const TArray<FRTLine> LevelLines = {
			L(ERTSpeaker::Narrator, LOCTEXT("CmpEnd1a", "Вода поднимается и больше не уходит. Дамба Сухих скрывается под волной.")),
			L(ERTSpeaker::Narrator, LOCTEXT("CmpEnd1b", "Верфь становится плавучим городом и богатеет. Море отдаёт всё, что прятало.")),
			L(ERTSpeaker::Watcher, LOCTEXT("CmpEnd1c", "Цикл завершён. Можно отдыхать.")),
			L(ERTSpeaker::Narrator, LOCTEXT("CmpEnd1d", "Гвоздь долго смотрит на восток, где была дамба.")),
			L(ERTSpeaker::Narrator, LOCTEXT("CmpEnd1e", "Ёрш больше не выходит на связь.")),
		};
		static const TArray<FRTLine> NoLines;
		return Index == 0 ? QuietLines : Index == 1 ? LevelLines : NoLines;
	}

	FText SpeakerName(ERTSpeaker Who)
	{
		switch (Who)
		{
		case ERTSpeaker::Narrator: return FText::GetEmpty();
		case ERTSpeaker::Gvozd: return LOCTEXT("CmpSpkGvozd", "Гвоздь");
		case ERTSpeaker::Watcher: return LOCTEXT("CmpSpkWatcher", "Смотритель");
		case ERTSpeaker::Sukhov: return LOCTEXT("CmpSpkSukhov", "Сухов");
		case ERTSpeaker::Yorsh: return LOCTEXT("CmpSpkYorsh", "Ёрш");
		case ERTSpeaker::Malyok: return LOCTEXT("CmpSpkMalyok", "Малёк");
		}
		return FText::GetEmpty();
	}

	FLinearColor SpeakerColor(ERTSpeaker Who)
	{
		switch (Who)
		{
		case ERTSpeaker::Narrator: return FLinearColor(0.81f, 0.74f, 0.62f);
		case ERTSpeaker::Gvozd: return FLinearColor(1.0f, 0.55f, 0.15f);
		case ERTSpeaker::Watcher: return FLinearColor(0.25f, 0.9f, 0.85f);
		case ERTSpeaker::Sukhov: return FLinearColor(1.0f, 0.3f, 0.27f);
		case ERTSpeaker::Yorsh: return FLinearColor(1.0f, 0.85f, 0.2f);
		case ERTSpeaker::Malyok: return FLinearColor(0.3f, 0.8f, 0.35f);
		}
		return FLinearColor::White;
	}
}

#undef LOCTEXT_NAMESPACE
