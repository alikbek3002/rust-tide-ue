#pragma once

#include "CoreMinimal.h"
#include "GameFramework/HUD.h"
#include "GameFramework/GameModeBase.h"
#include "RTTide.h"
#include "RTMatch.h"
#include "RTHUD.generated.h"

class ARTKrab;
class URTSave;

/**
 * Интерфейс поверх игры. Что рисовать, решает состояние боя (ARTMatch::State):
 * верфь (выбор машины, улучшение брони) → бой (счёт, таймер, маяки, прицел, кнопки для телефона) → итог.
 * Меню без UMG: кнопки — прямоугольники, нажатие проверяем сами каждый кадр (палец 0 или левая кнопка мыши).
 */
UCLASS()
class RUSTTIDE_API ARTHUD : public AHUD
{
	GENERATED_BODY()

public:
	virtual void DrawHUD() override;

private:
	/** Строка ленты событий боя: «Маяк Причал захвачен». */
	struct FFeedLine
	{
		FText Message;
		bool bGood = true;
		double Age = 0;
	};

	bool bBound = false;
	bool bMatchBound = false;
	bool bDebug = false;          // -RTDebug или -RTShots: кнопка «Фаза ›» и клавиша T в подсказке
	bool bNoSave = false;         // -RTShots: автосъёмка не трогает сохранение игрока
	FText Toast;
	double ToastT = 0;
	FText HitMark;
	double HitT = 0;
	FText BannerTitle, BannerText;
	double BannerT = 0;
	double LastTime = 0;
	/** Масштаб интерфейса: высота экрана / 720, от 1 до 2,6. Все размеры умножаются на него. */
	float Ui = 1.f;
	TArray<FFeedLine> Feed;

	UPROPERTY() TObjectPtr<URTSave> Save;
	ERTVehicleType Selected = ERTVehicleType::Crab;

	// ---- Состояние экранов
	bool bHaveInputMode = false;
	ERTMatchState InputModeState = ERTMatchState::Shipyard;
	ERTMatchState DrawnState = ERTMatchState::Shipyard;
	double Fps = 0;               // сглаженная частота кадров, для замеров на телефоне
	double StateAge = 0;          // с, сколько показан текущий экран (защита от случайного нажатия)
	bool bRewardPending = false;  // лом за этот бой ещё не записан
	int32 My = 0;                 // команда игрока этого устройства: «МЫ» на экране — это она

	// ---- Игра по сети
	bool bNetScreen = false;      // открыт экран «Игра по сети»
	FString JoinAddr;             // адрес хозяина игры, который набирают на экране
	FString LocalAddr;            // адрес этого телефона в сети Wi-Fi
	double NoticeT = 0;           // сколько ещё показывать сообщение о сети на верфи, с
	void DrawNet(ARTMatch* Match);
	/** На подключившемся телефоне нет игрового режима: остров, эффекты и звук создаём сами. */
	void EnsureClientWorld();
	void HostGame();
	void JoinGame();
	void LeaveNet();
	static FString FindLocalAddress();

	// ---- Нажатие в этом кадре (для меню)
	bool bPress = false;
	FVector2D PressAt = FVector2D::ZeroVector;
	bool bTouchWasDown = false;

	void Bind(ARTKrab* Tank, ARTTide* Tide, ARTMatch* Match);
	void OnMatchEvent(const FText& Message, bool bGood);
	void OnMatchState(ERTMatchState NewState);
	URTSave* GetSave();
	void StoreSave();

	// ---- Ввод меню
	void ReadMenuInput();
	void ApplyInputMode(ERTMatchState NewState);
	/** Нажали внутри прямоугольника? Нажатие тратится: одно касание — одна кнопка. */
	bool Hit(const FBox2D& Box);
	void UiClick();
	void StartBattle(ARTMatch* Match);
	void BuyArmor();

	// ---- Рисование
	void Panel(float X, float Y, float W, float H);
	void FillBox(const FBox2D& Box, const FLinearColor& Col);
	void Frame(const FBox2D& Box, const FLinearColor& Col, float Thick);
	void Bar(float X, float Y, float W, float H, double K, const FLinearColor& Col);
	void Text(const FText& S, float X, float Y, const FLinearColor& C, float Scale = 1.f, bool bCenter = false, bool bBig = false, float MaxW = 0.f);
	void TextRight(const FText& S, float RightX, float Y, const FLinearColor& C, float Scale = 1.f, bool bBig = false);
	FVector2D Measure(const FText& S, float Scale, bool bBig = false) const;
	float LineH(float Scale, bool bBig = false) const;
	void Circle(const FVector2D& C, float R, const FLinearColor& Col, float Thick, float From = 0.f, float To = 1.f);
	void Disc(const FVector2D& C, float R, const FLinearColor& Col);
	void Wave(const FVector2D& C, float Width, const FLinearColor& Col);
	bool MenuButton(const FBox2D& Box, const FText& Label, const FText& Sub, const FLinearColor& Col, bool bEnabled);
	/** Точка мира на экране. false — точка за краем экрана, тогда Out прижат к краю. */
	bool ScreenPoint(const FVector& World, FVector2D& Out, float Margin);

	// ---- Экраны
	void DrawShipyard(ARTMatch* Match);
	void DrawResult(ARTMatch* Match);
	void DrawMatch(ARTKrab* Tank, ARTTide* Tide, ARTMatch* Match);
	void DrawScoreboard(ARTMatch* Match);
	void DrawMarkers(ARTKrab* Tank, ARTTide* Tide, ARTMatch* Match);
	void DrawFeed(float Top);
	void DrawRespawn(ARTMatch* Match);
	void DrawScope();
	void DrawTouch(ARTKrab* Tank);
};

/** Собирает мир: прилив, эффекты, бой (ARTMatch), звук (ARTAudio), остров. Сажает игрока в машину. */
UCLASS()
class RUSTTIDE_API ARTGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	ARTGameMode();
	virtual void InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage) override;
	virtual APawn* SpawnDefaultPawnFor_Implementation(AController* NewPlayer, AActor* StartSpot) override;
	virtual void Tick(float DeltaSeconds) override;

private:
	/** Автосъёмка (-RTShots): игра сама ставит сцены, делает скриншоты в Saved/Shots и выходит. */
	bool bShots = false;
	int32 ShotStep = 0;
	int32 ShotFrame = 0;
	void ShotsTick();
};
