#include "RTHUD.h"
#include "RTInput.h"
#include "RTKrab.h"
#include "RTIsland.h"
#include "RTEffects.h"
#include "RTWorld.h"
#include "RTMatch.h"
#include "RTSave.h"
#include "RTAudio.h"
#include "RTCampaign.h"
#include "Engine/Canvas.h"
#include "Engine/Engine.h"
#include "Engine/Font.h"
#include "CanvasItem.h"
#include "GameFramework/PlayerController.h"
#include "Camera/PlayerCameraManager.h"
#include "InputCoreTypes.h"
#include "EngineUtils.h"
#include "UnrealClient.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "Kismet/GameplayStatics.h"
#include "RTTide.h"
#include "SocketSubsystem.h"
#include "IPAddress.h"

#define LOCTEXT_NAMESPACE "RustTide"

namespace
{
	const FLinearColor Bone(0.81f, 0.74f, 0.62f);
	const FLinearColor Mute(0.37f, 0.46f, 0.43f);
	const FLinearColor Rust(0.63f, 0.13f, 0.03f);
	const FLinearColor Hazard(0.75f, 0.45f, 0.05f);
	const FLinearColor Ready(0.23f, 0.72f, 0.26f);
	const FLinearColor PanelBg(0.004f, 0.012f, 0.014f, 0.72f);
	const FLinearColor SegLow(0.11f, 0.15f, 0.07f), SegHigh(0.03f, 0.15f, 0.17f), SegStorm(0.02f, 0.08f, 0.16f);
	// Цвета команд: мы зелёные, они красные, ничей маяк серый
	const FLinearColor ColOurs(0.3f, 0.8f, 0.35f);
	const FLinearColor ColTheirs(0.92f, 0.24f, 0.12f);
	const FLinearColor ColNeutral(0.6f, 0.6f, 0.56f);
	const FLinearColor ColWater(0.3f, 0.65f, 0.9f);
	const FLinearColor ColShade(0.004f, 0.012f, 0.014f, 0.82f); // затемнение под меню

	// ---- Игра по сети. Переживают перезагрузку уровня: при входе в сетевую игру интерфейс создаётся заново
	const TCHAR* const RTMapPath = TEXT("/Game/RustTide/Maps/L_Port");
	FString GNetJoinAddr;       // к кому сейчас подключаемся (пусто — никуда)
	double GNetJoinStart = 0;   // когда начали, с
	FText GNetNotice;           // что сказать игроку на верфи («не удалось подключиться»)
	bool GNetWasClient = false; // были подключены к чужой игре
	constexpr double RTJoinTimeout = 12;

	// ---- Кампания
	constexpr int32 RTCampFinal = 4;    // финал: перед ним выбор
	constexpr double RTRadioTime = 7;   // с, сколько видна реплика рации
	const FLinearColor ColCampShade(0.004f, 0.012f, 0.014f, 0.95f); // фон экранов кампании
	const FLinearColor ColCampBack(0.03f, 0.15f, 0.17f, 0.9f);      // «Назад», «На верфь»
	const FLinearColor ColCampGo(0.63f, 0.13f, 0.03f, 0.9f);        // «В бой», «Ещё раз»
	const FLinearColor ColCampMain(0.42f, 0.25f, 0.02f, 0.92f);     // кнопка «Кампания» и «Следующий бой»
	const FLinearColor ColCampDim(0.45f, 0.45f, 0.42f, 0.8f);       // закрытый бой
	const FLinearColor ColCampFaint(0.85f, 0.8f, 0.7f, 0.3f);       // тонкая рамка карточки

	FText Clock(double S)
	{
		const int32 T = FMath::Max(0, FMath::CeilToInt(S));
		return FText::FromString(FString::Printf(TEXT("%d:%02d"), T / 60, T % 60));
	}

	/** Таймер боя: мм:сс. */
	FText UiTimer(double S)
	{
		const int32 T = FMath::Max(0, FMath::CeilToInt(S));
		return FText::FromString(FString::Printf(TEXT("%02d:%02d"), T / 60, T % 60));
	}

	FText Meters(double V, bool bSign)
	{
		FString S = FString::Printf(TEXT("%.1f м"), FMath::Abs(V)).Replace(TEXT("."), TEXT(","));
		if (bSign) S = (V >= 0 ? TEXT("+") : TEXT("−")) + S;
		return FText::FromString(S);
	}

	FBox2D UiBox(float X, float Y, float W, float H)
	{
		return FBox2D(FVector2D(X, Y), FVector2D(X + W, Y + H));
	}

	FLinearColor UiOwnerColor(int32 Owner)
	{
		return Owner == 0 ? ColOurs : Owner == 1 ? ColTheirs : ColNeutral;
	}

	/** Первая буква имени маяка: «Причал» → «П». Заглавные через FText — так верно и для кириллицы. */
	FText UiLetter(const FText& Name)
	{
		return FText::FromString(Name.ToUpper().ToString().Left(1));
	}

	/** Роль машины для карточки на верфи: в какую фазу прилива она сильна. */
	void UiVehicleRole(ERTVehicleType Type, FText& Role, FText& Hint)
	{
		switch (Type)
		{
		case ERTVehicleType::Bulldozer:
			Role = LOCTEXT("HudRoleBulldozer", "ХОЗЯИН ОТЛИВА");
			Hint = LOCTEXT("HudHintBulldozer", "Глохнет в воде глубже 1 м");
			break;
		case ERTVehicleType::Harpoon:
			Role = LOCTEXT("HudRoleHarpoon", "ОХОТНИК ПРИЛИВА");
			Hint = LOCTEXT("HudHintHarpoon", "В отлив садится на мель");
			break;
		default:
			Role = LOCTEXT("HudRoleCrab", "АМФИБИЯ");
			Hint = LOCTEXT("HudHintCrab", "Едет везде, на плаву не стреляет");
			break;
		}
	}
}

// ---------------------------------------------------------------- рисование

void ARTHUD::Panel(float X, float Y, float W, float H)
{
	Canvas->K2_DrawTexture(nullptr, FVector2D(X, Y), FVector2D(W, H), FVector2D::ZeroVector, FVector2D::UnitVector, PanelBg, BLEND_Translucent);
}

void ARTHUD::FillBox(const FBox2D& Box, const FLinearColor& Col)
{
	Canvas->K2_DrawTexture(nullptr, Box.Min, Box.GetSize(), FVector2D::ZeroVector, FVector2D::UnitVector, Col, BLEND_Translucent);
}

void ARTHUD::Frame(const FBox2D& Box, const FLinearColor& Col, float Thick)
{
	DrawLine(Box.Min.X, Box.Min.Y, Box.Max.X, Box.Min.Y, Col, Thick);
	DrawLine(Box.Max.X, Box.Min.Y, Box.Max.X, Box.Max.Y, Col, Thick);
	DrawLine(Box.Max.X, Box.Max.Y, Box.Min.X, Box.Max.Y, Col, Thick);
	DrawLine(Box.Min.X, Box.Max.Y, Box.Min.X, Box.Min.Y, Col, Thick);
}

void ARTHUD::Bar(float X, float Y, float W, float H, double K, const FLinearColor& Col)
{
	FillBox(UiBox(X, Y, W, H), FLinearColor(0.f, 0.f, 0.f, 0.55f));
	FillBox(UiBox(X, Y, W * (float)FMath::Clamp(K, 0.0, 1.0), H), Col);
}

void ARTHUD::Text(const FText& S, float X, float Y, const FLinearColor& C, float Scale, bool bCenter, bool bBig, float MaxW)
{
	UFont* Font = bBig ? GEngine->GetLargeFont() : GEngine->GetMediumFont();
	float K = Scale * Ui;
	float W = 0, H = 0;
	GetTextSize(S.ToString(), W, H, Font, K);
	// Не влезает — ужимаем, а не обрезаем (длинные русские слова на узком телефоне)
	if (MaxW > 0 && W > MaxW)
	{
		K *= MaxW / W;
		W = MaxW;
	}
	FCanvasTextItem Item(FVector2D(bCenter ? X - W / 2 : X, Y), S, Font, C);
	Item.Scale = FVector2D(K, K);
	Item.EnableShadow(FLinearColor(0, 0, 0, 0.7f));
	Canvas->DrawItem(Item);
}

void ARTHUD::TextRight(const FText& S, float RightX, float Y, const FLinearColor& C, float Scale, bool bBig)
{
	Text(S, RightX - (float)Measure(S, Scale, bBig).X, Y, C, Scale, false, bBig);
}

FVector2D ARTHUD::Measure(const FText& S, float Scale, bool bBig) const
{
	float W = 0, H = 0;
	GetTextSize(S.ToString(), W, H, bBig ? GEngine->GetLargeFont() : GEngine->GetMediumFont(), Scale * Ui);
	return FVector2D(W, H);
}

float ARTHUD::LineH(float Scale, bool bBig) const
{
	return (float)Measure(FText::FromString(TEXT("ЯgЙ")), Scale, bBig).Y;
}

void ARTHUD::Circle(const FVector2D& C, float R, const FLinearColor& Col, float Thick, float From, float To)
{
	const int32 Seg = 48;
	for (int32 I = 0; I < Seg; ++I)
	{
		const float T0 = (float)I / Seg, T1 = (float)(I + 1) / Seg;
		if (T1 <= From || T0 >= To) continue;
		const float A0 = FMath::Max(T0, From) * UE_TWO_PI - UE_HALF_PI;
		const float A1 = FMath::Min(T1, To) * UE_TWO_PI - UE_HALF_PI;
		DrawLine(C.X + FMath::Cos(A0) * R, C.Y + FMath::Sin(A0) * R, C.X + FMath::Cos(A1) * R, C.Y + FMath::Sin(A1) * R, Col, Thick);
	}
}

/** Клавишу нажали: берём событие из нашего контроллера, чтобы не терять быстрые нажатия. */
static bool KeyHit(APlayerController* PC, const FKey& Key)
{
	if (!PC) return false;
	if (ARTPlayerController* RTPC = ARTPlayerController::Of(PC)) return RTPC->KeyPressed(Key);
	return PC->WasInputKeyJustPressed(Key);
}

void ARTHUD::Disc(const FVector2D& C, float R, const FLinearColor& Col)
{
	Canvas->K2_DrawPolygon(nullptr, C, FVector2D(R, R), 32, Col);
}

void ARTHUD::Wave(const FVector2D& C, float Width, const FLinearColor& Col)
{
	// Значок «под водой»: два гребня синусоиды
	const int32 Seg = 16;
	const float Amp = 3.f * Ui;
	auto At = [&C, Width, Amp](float T) { return FVector2D(C.X - Width / 2 + Width * T, C.Y + FMath::Sin(T * UE_TWO_PI * 2) * Amp); };
	for (int32 I = 0; I < Seg; ++I)
	{
		const FVector2D A = At((float)I / Seg);
		const FVector2D B = At((float)(I + 1) / Seg);
		DrawLine(A.X, A.Y, B.X, B.Y, Col, 2.f * Ui);
	}
}

bool ARTHUD::MenuButton(const FBox2D& Box, const FText& Label, const FText& Sub, const FLinearColor& Col, bool bEnabled)
{
	FillBox(Box, bEnabled ? Col : FLinearColor(0.06f, 0.06f, 0.06f, 0.85f));
	Frame(Box, bEnabled ? FLinearColor(0.85f, 0.8f, 0.7f, 0.75f) : FLinearColor(0.4f, 0.4f, 0.4f, 0.4f), 2.f * Ui);
	const FVector2D C = Box.GetCenter();
	const float MaxW = Box.GetSize().X - 20 * Ui;
	const float L1 = LineH(1.2f, true);
	const float L2 = Sub.IsEmpty() ? 0.f : LineH(0.75f);
	const float Top = C.Y - (L1 + L2) / 2;
	Text(Label, C.X, Top, bEnabled ? Bone : FLinearColor(0.5f, 0.5f, 0.48f), 1.2f, true, true, MaxW);
	if (!Sub.IsEmpty()) Text(Sub, C.X, Top + L1, FLinearColor(0.81f, 0.74f, 0.62f, bEnabled ? 0.8f : 0.45f), 0.75f, true, false, MaxW);
	return Hit(Box);
}

bool ARTHUD::ScreenPoint(const FVector& World, FVector2D& Out, float Margin)
{
	APlayerController* PC = GetOwningPlayerController();
	if (!PC || !PC->PlayerCameraManager) return false;
	const float W = Canvas->ClipX, H = Canvas->ClipY;
	const FVector2D Mid(W / 2, H / 2);
	FVector2D P = Mid;
	const bool bFront = PC->ProjectWorldLocationToScreen(World, P);
	if (bFront && P.X >= Margin && P.X <= W - Margin && P.Y >= Margin && P.Y <= H - Margin)
	{
		Out = P;
		return true;
	}
	// Вне экрана: направление от центра экрана, прижимаем к краю
	FVector2D Dir = P - Mid;
	if (!bFront)
	{
		// За спиной: проекции нет, берём направление в осях камеры (вправо, вниз)
		const FVector Local = PC->PlayerCameraManager->GetCameraRotation().UnrotateVector(World - PC->PlayerCameraManager->GetCameraLocation());
		Dir = FVector2D(Local.Y, -Local.Z);
		if (Dir.IsNearlyZero()) Dir = FVector2D(0, 1);
		// Почти точно сзади — к нижнему краю: «развернись»
		if (FMath::Abs(Dir.Y) < FMath::Abs(Dir.X) * 0.2f) Dir.Y = FMath::Abs(Dir.X) * 0.2f;
	}
	const float Hx = W / 2 - Margin, Hy = H / 2 - Margin;
	const float Kx = FMath::Abs(Dir.X) > 1e-3f ? Hx / FMath::Abs(Dir.X) : 1e9f;
	const float Ky = FMath::Abs(Dir.Y) > 1e-3f ? Hy / FMath::Abs(Dir.Y) : 1e9f;
	Out = Mid + Dir * FMath::Min(Kx, Ky);
	return false;
}

// ---------------------------------------------------------------- события и сохранение

void ARTHUD::Bind(ARTKrab* Tank, ARTTide* Tide, ARTMatch* Match)
{
	if (!bBound && Tank && Tide)
	{
		bBound = true;
		const bool bShots = FParse::Param(FCommandLine::Get(), TEXT("RTShots"));
		bDebug = bShots || FParse::Param(FCommandLine::Get(), TEXT("RTDebug"));
		bNoSave = bShots;
		Selected = (ERTVehicleType)FMath::Clamp((int32)GetSave()->LastVehicle, 0, 2);
		// Машина игрока одна на всю игру (после гибели возвращается та же), поэтому подписка одна
		Tank->OnMessage.AddLambda([this](const FText& T, bool bHit)
		{
			if (bHit) { HitMark = T; HitT = 0.9; }
			else { Toast = T; ToastT = 2.2; }
		});
		Tide->OnPhaseChanged.AddLambda([this](const FRTTidePhase& P, int32)
		{
			BannerTitle = P.Name;
			BannerText = P.Hint;
			BannerT = 3.2;
		});
	}
	if (!bMatchBound && Match)
	{
		bMatchBound = true;
		Match->OnEvent.AddUObject(this, &ARTHUD::OnMatchEvent);
		Match->OnStateChanged.AddUObject(this, &ARTHUD::OnMatchState);
		Match->OnRadio.AddUObject(this, &ARTHUD::OnRadioLine);
	}
}

void ARTHUD::OnRadioLine(const FRTLine& Line)
{
	// Реплика другого выбора в финале не звучит
	const ARTMatch* Match = ARTMatch::Get(this);
	if (Line.Text.IsEmpty() || (Match && Line.Choice >= 0 && Line.Choice != Match->Choice)) return;
	FRadioLine Item;
	Item.Line = Line;
	Radio.Add(Item);
	while (Radio.Num() > 2) Radio.RemoveAt(0);
	UiClick();
}

void ARTHUD::OnMatchEvent(const FText& Message, bool bGood)
{
	FFeedLine Line;
	Line.Message = Message;
	Line.bGood = bGood;
	Feed.Add(Line);
	while (Feed.Num() > 3) Feed.RemoveAt(0);
}

void ARTHUD::OnMatchState(ERTMatchState NewState)
{
	if (NewState == ERTMatchState::Playing)
	{
		bRewardPending = true;
		Feed.Reset();
		Radio.Reset();
		ResultMission = -1;
		bShowEnding = false;
		return;
	}
	// Лом за бой — ровно один раз, в момент перехода в «итог»
	ARTMatch* Match = ARTMatch::Get(this);
	if (NewState != ERTMatchState::Finished || !bRewardPending || !Match) return;
	bRewardPending = false;
	URTSave* Data = GetSave();
	Data->Scrap += FMath::Max(0, Match->ScrapEarned);
	Data->MatchesPlayed++;
	if (Match->Winner == My) Data->Wins++;
	// Кампания: победа открывает следующий бой, победа в финале даёт концовку
	if (Match->Mission >= 0 && GetNetMode() == NM_Standalone)
	{
		ResultMission = Match->Mission;
		// Выбор важен только в финале: в остальных боях строки «по выбору» не показываем
		ResultChoice = ResultMission != RTCampFinal ? -1 : Match->Choice >= 0 ? Match->Choice : Data->CampaignChoice;
		bResultWin = Match->Winner == My;
		bShowEnding = false;
		if (bResultWin)
		{
			Data->CampaignNext = FMath::Max(Data->CampaignNext, ResultMission + 1);
			if (ResultMission == RTCampFinal) Data->CampaignEnding = FMath::Clamp(ResultChoice, 0, 1);
		}
	}
	StoreSave();
}

URTSave* ARTHUD::GetSave()
{
	if (!Save) Save = URTSave::Load();
	return Save;
}

void ARTHUD::StoreSave()
{
	if (Save && !bNoSave) Save->Store();
}

// ---------------------------------------------------------------- ввод меню

void ARTHUD::ReadMenuInput()
{
	bPress = false;
	APlayerController* PC = GetOwningPlayerController();
	if (!PC) return;
	// Касание берём из очереди событий контроллера: опрос раз в кадр пропускал быстрые тапы и клики,
	// и меню не реагировало. В бою очередь разбирает сама машина (ARTKrab::ReadInput).
	ARTPlayerController* RTPC = ARTPlayerController::Of(PC);
	if (RTPC && DrawnState != ERTMatchState::Playing && RTPC->Taps.Num() > 0)
	{
		bPress = true;
		PressAt = RTPC->Taps[0];
		RTPC->Taps.Reset();
	}
	if (!RTPC)
	{
		double Tx = 0, Ty = 0;
		bool bDown = false;
		PC->GetInputTouchState(ETouchIndex::Touch1, Tx, Ty, bDown);
		if (bDown && !bTouchWasDown)
		{
			bPress = true;
			PressAt = FVector2D(Tx, Ty);
		}
		bTouchWasDown = bDown;
	}
	// Мышь на ноутбуке (в эмуляторе Android мышь приходит как палец)
	if (!bPress && PC->WasInputKeyJustPressed(EKeys::LeftMouseButton))
	{
		double Mx = 0, MouseY = 0;
		if (PC->GetMousePosition(Mx, MouseY))
		{
			bPress = true;
			PressAt = FVector2D(Mx, MouseY);
		}
	}
}

void ARTHUD::ApplyInputMode(ERTMatchState NewState)
{
	if (bHaveInputMode && InputModeState == NewState) return;
	APlayerController* PC = GetOwningPlayerController();
	if (!PC) return;
	bHaveInputMode = true;
	InputModeState = NewState;
	if (NewState == ERTMatchState::Playing)
	{
		// Бой: курсор спрятан, мышь захвачена окном — ей крутят обзор (первый клик только захватывает)
		PC->bShowMouseCursor = false;
		PC->SetInputMode(FInputModeGameOnly());
	}
	else
	{
		// Меню: курсор виден и свободен, клик доходит до HUD и не крутит камеру
		FInputModeGameAndUI Mode;
		Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		Mode.SetHideCursorDuringCapture(false);
		PC->bShowMouseCursor = true;
		PC->SetInputMode(Mode);
	}
}

bool ARTHUD::Hit(const FBox2D& Box)
{
	if (!bPress || !Box.IsInside(PressAt)) return false;
	bPress = false;
	return true;
}

void ARTHUD::UiClick()
{
	if (ARTAudio* Audio = ARTAudio::Get(this)) Audio->PlayUI(ERTSound::Click);
}

void ARTHUD::StartBattle(ARTMatch* Match)
{
	URTSave* Data = GetSave();
	Data->LastVehicle = (uint8)Selected;
	StoreSave();
	UiClick();
	Match->PlayerArmorLevel = Data->ArmorLevel;
	Match->StartMatch(Selected);
}

void ARTHUD::BuyArmor()
{
	URTSave* Data = GetSave();
	const int32 Cost = Data->NextArmorCost();
	if (Cost <= 0 || Data->Scrap < Cost)
	{
		// Нельзя: глухой щелчок
		if (ARTAudio* Audio = ARTAudio::Get(this)) Audio->PlayUI(ERTSound::Click, 0.6f, 0.55f);
		return;
	}
	Data->Scrap -= Cost;
	Data->ArmorLevel++;
	StoreSave();
	UiClick();
}

void ARTHUD::OpenCamp(ERTCampScreen NewScreen)
{
	CampScreen = NewScreen;
	CampAge = 0;
}

void ARTHUD::StartCampaignBattle(ARTMatch* Match, int32 Index)
{
	const TArray<FRTMission>& All = RTCampaign::Missions();
	if (!Match || !All.IsValidIndex(Index)) return;
	const FRTMission& M = All[Index];
	URTSave* Data = GetSave();
	// Машина: если бой разрешает любую — та, что выбрана на верфи, иначе машина боя
	const ERTVehicleType Ride = M.bAnyVehicle ? Selected : M.Vehicle;
	if (M.bAnyVehicle)
	{
		Data->LastVehicle = (uint8)Selected;
		StoreSave();
	}
	UiClick();
	CampScreen = ERTCampScreen::None;
	Match->PlayerArmorLevel = Data->ArmorLevel;
	Match->StartCampaign(Index, Index == RTCampFinal ? Data->CampaignChoice : -1, Ride);
}

// ---------------------------------------------------------------- реплики (вступление, брифинг, рация, итог)

void ARTHUD::Wrap(const FString& S, float Scale, float FirstW, float RestW, TArray<FString>& Out) const
{
	TArray<FString> Paras;
	S.ParseIntoArray(Paras, TEXT("\n"), false);
	for (const FString& Para : Paras)
	{
		TArray<FString> Words;
		Para.ParseIntoArray(Words, TEXT(" "), true);
		FString Cur;
		for (const FString& Word : Words)
		{
			const FString Try = Cur.IsEmpty() ? Word : Cur + TEXT(" ") + Word;
			const float Limit = Out.Num() == 0 ? FirstW : RestW;
			if (!Cur.IsEmpty() && (float)Measure(FText::FromString(Try), Scale).X > Limit)
			{
				Out.Add(Cur);
				Cur = Word;
			}
			else
			{
				Cur = Try;
			}
		}
		Out.Add(Cur);
	}
	if (Out.Num() == 0) Out.Add(FString());
}

float ARTHUD::SpeakLine(const FRTLine& Line, float X, float Y, float MaxW, float Scale, float Alpha, bool bDraw)
{
	const float Lh = LineH(Scale);
	const FText Name = Line.Who == ERTSpeaker::Narrator ? FText::GetEmpty() : RTCampaign::SpeakerName(Line.Who);
	float Indent = 0;
	if (!Name.IsEmpty())
	{
		const FText Tag = FText::Format(LOCTEXT("CampHudSpeaker", "{0}:"), Name.ToUpper());
		Indent = (float)Measure(Tag, Scale).X + 10 * Ui;
		if (bDraw)
		{
			FLinearColor NameCol = RTCampaign::SpeakerColor(Line.Who);
			NameCol.A *= Alpha;
			Text(Tag, X, Y, NameCol, Scale);
		}
	}
	// Имя длинное, а места мало — текст с новой строки
	float FirstX = X + Indent;
	float FirstW = MaxW - Indent;
	float Shift = 0;
	if (FirstW < MaxW * 0.3f)
	{
		FirstX = X;
		FirstW = MaxW;
		Shift = Lh;
	}
	TArray<FString> Rows;
	Wrap(Line.Text.ToString(), Scale, FirstW, MaxW, Rows);
	if (bDraw)
	{
		// Текст автора — приглушённый, речь — светлая
		const FLinearColor Base = Name.IsEmpty() ? FLinearColor(0.72f, 0.74f, 0.7f) : Bone;
		const FLinearColor RowCol(Base.R, Base.G, Base.B, Base.A * Alpha);
		for (int32 I = 0; I < Rows.Num(); ++I)
		{
			Text(FText::FromString(Rows[I]), I == 0 ? FirstX : X, Y + Shift + I * Lh, RowCol, Scale, false, false, I == 0 ? FirstW : MaxW);
		}
	}
	return Shift + Rows.Num() * Lh;
}

float ARTHUD::SpeakLines(const TArray<FRTLine>& Lines, float X, float Y, float MaxW, float Scale, int32 InChoice, bool bDraw)
{
	const float Gap = 8 * Ui * Scale;
	float Hgt = 0;
	for (const FRTLine& L : Lines)
	{
		if (L.Choice >= 0 && L.Choice != InChoice) continue;
		if (Hgt > 0) Hgt += Gap;
		Hgt += SpeakLine(L, X, Y + Hgt, MaxW, Scale, 1.f, bDraw);
	}
	return Hgt;
}

float ARTHUD::FitLines(const TArray<FRTLine>& Lines, float MaxW, float MaxH, float Scale, int32 InChoice)
{
	float K = Scale;
	for (int32 Step = 0; Step < 4; ++Step)
	{
		const float Need = SpeakLines(Lines, 0, 0, MaxW, K, InChoice, false);
		if (Need <= MaxH || K <= 0.6f) break;
		K = FMath::Max(0.6f, K * FMath::Max(0.75f, MaxH / Need));
	}
	return K;
}

FText ARTHUD::CampGoalNow(const ARTMatch* Match) const
{
	const FRTMission* M = Match ? Match->CurrentMission() : nullptr;
	if (!M) return FText::GetEmpty();
	const int32 Us = My == 1 ? 1 : 0;
	switch (M->GoalType)
	{
	case ERTGoal::Crates:
		return FText::Format(LOCTEXT("CampHudGoalCrates", "Ящики: {0} из {1} · у врагов {2}"),
			FText::AsNumber(Match->GoalCrates[Us]), FText::AsNumber(M->GoalCount), FText::AsNumber(Match->GoalCrates[1 - Us]));
	case ERTGoal::AllBeacons:
		if (Match->HoldAll > 0)
		{
			return FText::Format(LOCTEXT("CampHudGoalHold", "Все мачты наши: {0} из {1} с"), FText::AsNumber(FMath::FloorToInt(Match->HoldAll)), FText::AsNumber(M->GoalCount));
		}
		return FText::Format(LOCTEXT("CampHudGoalHoldStart", "Захвати все три мачты и держи {0} с"), FText::AsNumber(M->GoalCount));
	default:
		return M->Goal;
	}
}

// ---------------------------------------------------------------- вступление и экраны кампании

void ARTHUD::DrawIntro()
{
	const float W = Canvas->ClipX, H = Canvas->ClipY;
	const float Pad = 16 * Ui;
	URTSave* Data = GetSave();
	APlayerController* PC = GetOwningPlayerController();
	const TArray<TArray<FRTLine>>& Pages = RTCampaign::Intro();
	const int32 Count = Pages.Num();
	FillBox(UiBox(0, 0, W, H), FLinearColor(0.f, 0.f, 0.f, 0.97f));
	bool bDone = Count == 0;
	if (!bDone)
	{
		IntroPage = FMath::Clamp(IntroPage, 0, Count - 1);
		const bool bLast = IntroPage == Count - 1;
		Text(LOCTEXT("CampHudIntroTitle", "РЖАВЫЙ ПРИЛИВ · ПОСЛЕДНИЙ ЦИКЛ"), W / 2, H * 0.04f, Hazard, 1.3f, true, true, W * 0.7f);
		Text(FText::Format(LOCTEXT("CampHudIntroPage", "{0} / {1}"), FText::AsNumber(IntroPage + 1), FText::AsNumber(Count)), W / 2, H * 0.04f + LineH(1.3f, true), Mute, 0.85f, true);

		const float BtnH = LineH(1.2f, true) + LineH(0.75f) + 24 * Ui;
		const float ColW = FMath::Min(W * 0.7f, 1100 * Ui);
		const float Top = H * 0.2f;
		const float Bottom = H - Pad - BtnH - 20 * Ui;
		const TArray<FRTLine>& Page = Pages[IntroPage];
		const float K = FitLines(Page, ColW, Bottom - Top, 1.6f, -1);
		const float Need = SpeakLines(Page, 0, 0, ColW, K, -1, false);
		SpeakLines(Page, W / 2 - ColW / 2, Top + FMath::Max(0.f, (Bottom - Top - Need) / 2), ColW, K, -1, true);

		const FBox2D SkipBox = UiBox(Pad, H - Pad - BtnH, FMath::Min(300 * Ui, W * 0.26f), BtnH);
		const float NextW = FMath::Min(380 * Ui, W * 0.3f);
		const FBox2D NextBox = UiBox(W - Pad - NextW, H - Pad - BtnH, NextW, BtnH);
		const bool bSkip = MenuButton(SkipBox, LOCTEXT("CampHudSkip", "ПРОПУСТИТЬ"), LOCTEXT("CampHudSkipSub", "Esc"), ColCampBack, true)
			|| (PC && KeyHit(PC, EKeys::Escape));
		const bool bNext = MenuButton(NextBox, bLast ? LOCTEXT("CampHudIntroGo", "НАЧАТЬ") : LOCTEXT("CampHudIntroNext", "ДАЛЬШЕ"), LOCTEXT("CampHudIntroNextSub", "Enter"), ColCampGo, true)
			|| (PC && (KeyHit(PC, EKeys::Enter) || KeyHit(PC, EKeys::SpaceBar)));
		const bool bOk = CampAge > 0.3;
		if (bOk && bSkip)
		{
			UiClick();
			bDone = true;
		}
		else if (bOk && bNext)
		{
			UiClick();
			if (bLast) bDone = true;
			else
			{
				IntroPage++;
				CampAge = 0;
			}
		}
	}
	if (bDone)
	{
		Data->bIntroSeen = true;
		IntroPage = 0;
		CampAge = 0;
		StoreSave();
	}
}

void ARTHUD::DrawCampList()
{
	const float W = Canvas->ClipX, H = Canvas->ClipY;
	const float Pad = 16 * Ui;
	URTSave* Data = GetSave();
	APlayerController* PC = GetOwningPlayerController();
	const TArray<FRTMission>& All = RTCampaign::Missions();
	const int32 N = All.Num();
	const int32 NextFight = FMath::Max(0, Data->CampaignNext);
	const bool bOk = StateAge > 0.3 && CampAge > 0.25;
	FillBox(UiBox(0, 0, W, H), ColCampShade);

	float Y = H * 0.03f;
	Text(LOCTEXT("CampHudListTitle", "КАМПАНИЯ · ПОСЛЕДНИЙ ЦИКЛ"), W / 2, Y, Bone, 2.f, true, true, W * 0.7f);
	Y += LineH(2.f, true) + 2 * Ui;
	const bool bFinished = Data->CampaignEnding >= 0;
	const FText Progress = bFinished
		? FText::Format(LOCTEXT("CampHudListDone", "Кампания пройдена · концовка «{0}» · любой бой можно переиграть"), RTCampaign::EndingTitle(FMath::Clamp(Data->CampaignEnding, 0, 1)))
		: FText::Format(LOCTEXT("CampHudListProgress", "Пройдено боёв: {0} из {1}"), FText::AsNumber(FMath::Min(NextFight, N)), FText::AsNumber(N));
	Text(Progress, W / 2, Y, bFinished ? Hazard : Mute, 0.9f, true, false, W - 2 * Pad);
	Y += LineH(0.9f) + 12 * Ui;

	const float BtnH = LineH(1.2f, true) + LineH(0.75f) + 24 * Ui;
	const FBox2D BackBox = UiBox(Pad, H - Pad - BtnH, FMath::Min(260 * Ui, W * 0.22f), BtnH);
	const bool bBack = MenuButton(BackBox, LOCTEXT("CampHudListBack", "НАЗАД"), LOCTEXT("CampHudListBackSub", "на верфь · Esc"), ColCampBack, true);

	// Бои списком над кнопкой «Назад»: пройденные с галочкой, следующий открыт, дальше закрыты
	const float ColX = W * 0.14f, ColW = W * 0.72f;
	const float Gap = 10 * Ui;
	const float Bottom = BackBox.Min.Y - 12 * Ui;
	const float LTitle = LineH(1.1f, true), LGoal = LineH(0.8f);
	const float RowH = N > 0 ? FMath::Min((Bottom - Y - Gap * (N - 1)) / N, LTitle + LGoal + 30 * Ui) : 0.f;
	const float StatusW = 190 * Ui;
	int32 Picked = -1;
	for (int32 I = 0; I < N; ++I)
	{
		const FRTMission& M = All[I];
		const bool bPassed = I < NextFight;
		const bool bOpen = I <= NextFight;
		const bool bNextOne = I == NextFight;
		const FBox2D Row = UiBox(ColX, Y + I * (RowH + Gap), ColW, RowH);
		if (Hit(Row) && bOpen && bOk) Picked = I;
		FillBox(Row, bOpen ? FLinearColor(0.02f, 0.05f, 0.05f, 0.92f) : FLinearColor(0.03f, 0.03f, 0.03f, 0.7f));
		Frame(Row, bNextOne ? Hazard : bPassed ? ColOurs : ColCampFaint, (bNextOne ? 3.f : 1.5f) * Ui);

		const float Cy = Row.GetCenter().Y;
		Text(FText::AsNumber(I + 1), Row.Min.X + 36 * Ui, Cy - LineH(1.4f, true) / 2, bOpen ? Hazard : ColCampDim, 1.4f, true, true);
		const float Tx = Row.Min.X + 72 * Ui;
		const float TextW = Row.Max.X - StatusW - Tx - 10 * Ui;
		const float Ty = Cy - (LTitle + LGoal) / 2;
		Text(M.Title.ToUpper(), Tx, Ty, bOpen ? Bone : ColCampDim, 1.1f, false, true, TextW);
		Text(M.Goal, Tx, Ty + LTitle, bOpen ? Mute : ColCampDim, 0.8f, false, false, TextW);

		// Состояние справа: галочка, «открыт» или «закрыт»
		const float Rx = Row.Max.X - 18 * Ui;
		const float Sy = Cy - LineH(0.9f) / 2;
		if (bPassed)
		{
			const FText DoneText = LOCTEXT("CampHudPassed", "пройден");
			TextRight(DoneText, Rx, Sy, ColOurs, 0.9f);
			const float Mx = Rx - (float)Measure(DoneText, 0.9f).X - 26 * Ui;
			DrawLine(Mx - 10 * Ui, Cy, Mx - 3 * Ui, Cy + 8 * Ui, ColOurs, 4.f * Ui);
			DrawLine(Mx - 3 * Ui, Cy + 8 * Ui, Mx + 11 * Ui, Cy - 9 * Ui, ColOurs, 4.f * Ui);
		}
		else if (bOpen)
		{
			TextRight(LOCTEXT("CampHudOpen", "открыт · Enter"), Rx, Sy, Hazard, 0.9f);
		}
		else
		{
			TextRight(LOCTEXT("CampHudLocked", "закрыт"), Rx, Sy, ColCampDim, 0.9f);
		}
	}

	// Клавиатура: 1–5 — бой, Enter — следующий, Esc — назад
	bool bEsc = false;
	if (PC && bOk)
	{
		static const FKey Digits[5] = { EKeys::One, EKeys::Two, EKeys::Three, EKeys::Four, EKeys::Five };
		for (int32 I = 0; I < 5 && I < N; ++I)
		{
			if (KeyHit(PC, Digits[I]) && I <= NextFight) Picked = I;
		}
		if (KeyHit(PC, EKeys::Enter) && N > 0) Picked = FMath::Min(NextFight, N - 1);
		bEsc = KeyHit(PC, EKeys::Escape);
	}
	if (Picked >= 0)
	{
		UiClick();
		CampIndex = Picked;
		// Финал без выбора — сначала выбор
		OpenCamp((Picked == RTCampFinal && Data->CampaignChoice < 0) ? ERTCampScreen::Choice : ERTCampScreen::Briefing);
		return;
	}
	if ((bBack && bOk) || bEsc)
	{
		UiClick();
		OpenCamp(ERTCampScreen::None);
	}
}

void ARTHUD::DrawCampChoice()
{
	const float W = Canvas->ClipX, H = Canvas->ClipY;
	const float Pad = 16 * Ui;
	URTSave* Data = GetSave();
	APlayerController* PC = GetOwningPlayerController();
	const bool bOk = StateAge > 0.3 && CampAge > 0.4;
	FillBox(UiBox(0, 0, W, H), ColCampShade);

	float Y = H * 0.03f;
	Text(LOCTEXT("CampHudChoiceTitle", "ВЫБОР ПЕРЕД ФИНАЛОМ"), W / 2, Y, Hazard, 1.6f, true, true, W * 0.7f);
	Y += LineH(1.6f, true) + 8 * Ui;
	const TArray<FRTLine>& Ask = RTCampaign::ChoiceQuestion();
	const float AskW = FMath::Min(W * 0.8f, 1500 * Ui);
	const float AskK = FitLines(Ask, AskW, H * 0.2f, 1.3f, -1);
	Y += SpeakLines(Ask, W / 2 - AskW / 2, Y, AskW, AskK, -1, true) + 18 * Ui;

	const float BtnH = LineH(1.2f, true) + LineH(0.75f) + 24 * Ui;
	const FBox2D BackBox = UiBox(Pad, H - Pad - BtnH, FMath::Min(260 * Ui, W * 0.22f), BtnH);
	const bool bBack = MenuButton(BackBox, LOCTEXT("CampHudChoiceBack", "НАЗАД"), LOCTEXT("CampHudChoiceBackSub", "Esc"), ColCampBack, true);

	// Две большие кнопки рядом, под каждой — что будет
	const float Gap = 30 * Ui;
	const float OptW = FMath::Min((W - 2 * Pad - Gap) / 2, W * 0.42f);
	const float OptH = LineH(1.2f, true) + LineH(0.75f) + 50 * Ui;
	const float TextBottom = BackBox.Min.Y - 14 * Ui;
	int32 Pick = -1;
	for (int32 I = 0; I < 2; ++I)
	{
		const FBox2D Opt = UiBox(I == 0 ? W / 2 - Gap / 2 - OptW : W / 2 + Gap / 2, Y, OptW, OptH);
		const FLinearColor Sc = RTCampaign::SpeakerColor(I == 0 ? ERTSpeaker::Sukhov : ERTSpeaker::Watcher);
		const bool bCurrent = Data->CampaignChoice == I;
		const FText Sub = bCurrent ? LOCTEXT("CampHudChoiceNow", "выбрано сейчас") : FText::Format(LOCTEXT("CampHudChoiceKey", "клавиша {0}"), FText::AsNumber(I + 1));
		if (MenuButton(Opt, RTCampaign::ChoiceTitle(I).ToUpper(), Sub, FLinearColor(Sc.R * 0.35f, Sc.G * 0.35f, Sc.B * 0.35f, 0.92f), true) && bOk) Pick = I;
		if (bCurrent) Frame(Opt, Hazard, 3.f * Ui);
		const TArray<FRTLine>& About = RTCampaign::ChoiceText(I);
		const float Ty = Opt.Max.Y + 14 * Ui;
		const float K = FitLines(About, OptW, TextBottom - Ty, 1.2f, I);
		SpeakLines(About, Opt.Min.X, Ty, OptW, K, I, true);
	}

	bool bEsc = false;
	if (PC && bOk)
	{
		if (KeyHit(PC, EKeys::One)) Pick = 0;
		if (KeyHit(PC, EKeys::Two)) Pick = 1;
		if (KeyHit(PC, EKeys::Enter) && Data->CampaignChoice >= 0) Pick = FMath::Clamp(Data->CampaignChoice, 0, 1);
		bEsc = KeyHit(PC, EKeys::Escape);
	}
	if (Pick >= 0)
	{
		UiClick();
		Data->CampaignChoice = Pick;
		StoreSave();
		CampIndex = RTCampFinal;
		OpenCamp(ERTCampScreen::Briefing);
		return;
	}
	if ((bBack && bOk) || bEsc)
	{
		UiClick();
		OpenCamp(Data->CampaignChoice >= 0 ? ERTCampScreen::Briefing : ERTCampScreen::List);
	}
}

void ARTHUD::DrawBriefing(ARTMatch* Match)
{
	const TArray<FRTMission>& All = RTCampaign::Missions();
	if (!All.IsValidIndex(CampIndex))
	{
		OpenCamp(ERTCampScreen::List);
		return;
	}
	URTSave* Data = GetSave();
	const bool bFinal = CampIndex == RTCampFinal;
	if (bFinal && Data->CampaignChoice < 0)
	{
		OpenCamp(ERTCampScreen::Choice);
		return;
	}
	const FRTMission& M = All[CampIndex];
	const float W = Canvas->ClipX, H = Canvas->ClipY;
	const float Pad = 16 * Ui;
	APlayerController* PC = GetOwningPlayerController();
	const bool bOk = StateAge > 0.3 && CampAge > 0.3;
	const int32 Pick = bFinal ? FMath::Clamp(Data->CampaignChoice, 0, 1) : -1;
	FillBox(UiBox(0, 0, W, H), ColCampShade);

	// Шапка: номер, название, цель, машина
	float Y = H * 0.03f;
	Text(FText::Format(LOCTEXT("CampHudFightNo", "БОЙ {0} ИЗ {1}"), FText::AsNumber(CampIndex + 1), FText::AsNumber(All.Num())), W / 2, Y, Mute, 0.9f, true);
	Y += LineH(0.9f);
	Text(M.Title.ToUpper(), W / 2, Y, Bone, 2.f, true, true, W * 0.8f);
	Y += LineH(2.f, true) + 2 * Ui;
	Text(FText::Format(LOCTEXT("CampHudGoal", "Цель: {0}"), M.Goal), W / 2, Y, Hazard, 1.1f, true, true, W - 2 * Pad);
	Y += LineH(1.1f, true) + 6 * Ui;
	const ERTVehicleType Ride = M.bAnyVehicle ? Selected : M.Vehicle;
	const FText RideName = ARTKrab::Spec(Ride).Name.ToUpper();
	const FText RideLine = M.bAnyVehicle
		? FText::Format(LOCTEXT("CampHudRideAny", "Машина: {0} — та, что выбрана на верфи"), RideName)
		: FText::Format(LOCTEXT("CampHudRide", "Машина: {0}"), RideName);
	Text(RideLine, W / 2, Y, Bone, 0.95f, true, false, W - 2 * Pad);
	Y += LineH(0.95f) + 4 * Ui;
	if (bFinal)
	{
		Text(FText::Format(LOCTEXT("CampHudYourChoice", "Твой выбор: {0}"), RTCampaign::ChoiceTitle(Pick)), W / 2, Y, Hazard, 0.95f, true, false, W - 2 * Pad);
		Y += LineH(0.95f) + 4 * Ui;
	}
	Y += 10 * Ui;

	// Кнопки внизу: «Назад» слева, «В бой» справа, «изменить выбор» посередине (только финал)
	const float BtnH = LineH(1.2f, true) + LineH(0.75f) + 24 * Ui;
	const FBox2D BackBox = UiBox(Pad, H - Pad - BtnH, FMath::Min(260 * Ui, W * 0.22f), BtnH);
	const float GoW = FMath::Min(420 * Ui, W * 0.3f);
	const FBox2D GoBox = UiBox(W - Pad - GoW, H - Pad - BtnH, GoW, BtnH);
	const bool bBack = MenuButton(BackBox, LOCTEXT("CampHudBriefBack", "НАЗАД"), LOCTEXT("CampHudBriefBackSub", "к списку боёв · Esc"), ColCampBack, true);
	const bool bGo = MenuButton(GoBox, LOCTEXT("CampHudGo", "В БОЙ"), LOCTEXT("CampHudGoSub", "Enter"), ColCampGo, true);
	bool bChange = false;
	if (bFinal)
	{
		const float Cw = FMath::Min(300 * Ui, W * 0.2f);
		const float Ch = LineH(0.85f) + 16 * Ui;
		const FBox2D ChangeBox = UiBox(W / 2 - Cw / 2, H - Pad - Ch, Cw, Ch);
		FillBox(ChangeBox, ColCampBack);
		Frame(ChangeBox, ColCampFaint, 1.5f * Ui);
		Text(LOCTEXT("CampHudChange", "изменить выбор"), W / 2, ChangeBox.Min.Y + 8 * Ui, Bone, 0.85f, true, false, Cw - 16 * Ui);
		bChange = Hit(ChangeBox);
	}

	// Реплики брифинга карточкой между шапкой и кнопками
	const float ColW = FMath::Min(W * 0.76f, 1500 * Ui);
	const float Room = GoBox.Min.Y - 14 * Ui - Y - 28 * Ui;
	const float K = FitLines(M.Briefing, ColW, Room, 1.35f, Pick);
	const float Need = SpeakLines(M.Briefing, 0, 0, ColW, K, Pick, false);
	if (Need > 0)
	{
		const FBox2D Card = UiBox(W / 2 - ColW / 2 - 18 * Ui, Y, ColW + 36 * Ui, Need + 28 * Ui);
		FillBox(Card, PanelBg);
		Frame(Card, ColCampFaint, 1.5f * Ui);
		SpeakLines(M.Briefing, W / 2 - ColW / 2, Y + 14 * Ui, ColW, K, Pick, true);
	}

	bool bEnter = false, bEsc = false;
	if (PC && bOk)
	{
		bEnter = KeyHit(PC, EKeys::Enter) || KeyHit(PC, EKeys::SpaceBar);
		bEsc = KeyHit(PC, EKeys::Escape);
	}
	if (!bOk) return;
	if (bGo || bEnter)
	{
		StartCampaignBattle(Match, CampIndex);
		return;
	}
	if (bChange)
	{
		UiClick();
		OpenCamp(ERTCampScreen::Choice);
		return;
	}
	if (bBack || bEsc)
	{
		UiClick();
		OpenCamp(ERTCampScreen::List);
	}
}

void ARTHUD::DrawCampResult(ARTMatch* Match)
{
	const TArray<FRTMission>& All = RTCampaign::Missions();
	if (!All.IsValidIndex(ResultMission))
	{
		DrawResult(Match);
		return;
	}
	const FRTMission& M = All[ResultMission];
	const float W = Canvas->ClipX, H = Canvas->ClipY;
	const float Pad = 16 * Ui;
	URTSave* Data = GetSave();
	APlayerController* PC = GetOwningPlayerController();
	const bool bOk = StateAge > 1.0; // палец, стрелявший в последнюю секунду, не жмёт кнопку сам
	const bool bFinal = ResultMission == RTCampFinal;
	FillBox(UiBox(0, 0, W, H), ColCampShade);

	FText Title = LOCTEXT("CampHudDraw", "НИЧЬЯ");
	FLinearColor TitleCol = Hazard;
	if (bResultWin) { Title = LOCTEXT("CampHudWin", "ПОБЕДА"); TitleCol = Ready; }
	else if (Match->Winner >= 0) { Title = LOCTEXT("CampHudLose", "ПОРАЖЕНИЕ"); TitleCol = FLinearColor(0.9f, 0.2f, 0.08f); }

	float Y = H * 0.04f;
	Text(FText::Format(LOCTEXT("CampHudResultOf", "Бой {0} из {1} · {2}"), FText::AsNumber(ResultMission + 1), FText::AsNumber(All.Num()), M.Title), W / 2, Y, Mute, 0.95f, true, false, W - 2 * Pad);
	Y += LineH(0.95f);
	Text(Title, W / 2, Y, TitleCol, 2.4f, true, true, W - 2 * Pad);
	Y += LineH(2.4f, true);
	Text(FText::Format(LOCTEXT("CampHudScore", "МЫ {0} : {1} ОНИ"), FText::AsNumber(FMath::FloorToInt(Match->Score[My])), FText::AsNumber(FMath::FloorToInt(Match->Score[1 - My]))),
		W / 2, Y, Bone, 1.1f, true, true);
	Y += LineH(1.1f, true) + 14 * Ui;

	// Кнопки внизу, над ними лом
	const float BtnH = LineH(1.2f, true) + LineH(0.75f) + 24 * Ui;
	const float BtnY = H - Pad - BtnH;
	const float Bw = FMath::Min(420 * Ui, W * 0.32f);
	const float ScrapY = BtnY - 14 * Ui - LineH(1.3f, true) - LineH(0.85f);
	Text(FText::Format(LOCTEXT("CampHudScrap", "ЛОМ +{0}"), FText::AsNumber(Match->ScrapEarned)), W / 2, ScrapY, Hazard, 1.3f, true, true);
	Text(FText::Format(LOCTEXT("CampHudScrapTotal", "Всего лома: {0}"), FText::AsNumber(Data->Scrap)), W / 2, ScrapY + LineH(1.3f, true), Mute, 0.85f, true);

	// Продолжение истории карточкой
	const TArray<FRTLine>& Story = bResultWin ? M.AfterWin : M.AfterLose;
	const float ColW = FMath::Min(W * 0.72f, 1400 * Ui);
	const float Room = ScrapY - 14 * Ui - Y - 28 * Ui;
	const float K = FitLines(Story, ColW, Room, 1.3f, ResultChoice);
	const float Need = SpeakLines(Story, 0, 0, ColW, K, ResultChoice, false);
	if (Need > 0)
	{
		const FBox2D Card = UiBox(W / 2 - ColW / 2 - 18 * Ui, Y, ColW + 36 * Ui, Need + 28 * Ui);
		FillBox(Card, PanelBg);
		Frame(Card, ColCampFaint, 1.5f * Ui);
		SpeakLines(Story, W / 2 - ColW / 2, Y + 14 * Ui, ColW, K, ResultChoice, true);
	}

	// Победа в финале → концовка; победа → следующий бой; поражение или ничья → ещё раз
	const bool bToEnding = bResultWin && bFinal;
	const bool bHasNext = bResultWin && !bFinal && All.IsValidIndex(ResultMission + 1);
	bool bMain = false, bYard = false;
	if (bToEnding)
	{
		bMain = MenuButton(UiBox(W / 2 - Bw / 2, BtnY, Bw, BtnH), LOCTEXT("CampHudToEnding", "ДАЛЬШЕ"), LOCTEXT("CampHudToEndingSub", "чем всё кончилось · Enter"), ColCampGo, true);
	}
	else
	{
		bYard = MenuButton(UiBox(W / 2 - 12 * Ui - Bw, BtnY, Bw, BtnH), LOCTEXT("CampHudToYard", "НА ВЕРФЬ"), LOCTEXT("CampHudToYardSub", "броня и машины · Esc"), ColCampBack, true);
		const FText MainLabel = bHasNext ? LOCTEXT("CampHudNextFight", "СЛЕДУЮЩИЙ БОЙ")
			: bResultWin ? LOCTEXT("CampHudToList", "К СПИСКУ БОЁВ")
			: LOCTEXT("CampHudRetry", "ЕЩЁ РАЗ");
		bMain = MenuButton(UiBox(W / 2 + 12 * Ui, BtnY, Bw, BtnH), MainLabel, LOCTEXT("CampHudMainSub", "Enter"), bResultWin ? ColCampMain : ColCampGo, true);
	}
	if (PC)
	{
		if (KeyHit(PC, EKeys::Enter) || KeyHit(PC, EKeys::SpaceBar)) bMain = true;
		if (KeyHit(PC, EKeys::Escape))
		{
			if (bToEnding) bMain = true;
			else bYard = true;
		}
	}
	if (!bOk) return;
	if (bMain && bToEnding)
	{
		UiClick();
		bShowEnding = true;
		CampAge = 0;
		return;
	}
	if (bMain && bResultWin)
	{
		UiClick();
		Match->ReturnToShipyard();
		if (bHasNext)
		{
			CampIndex = ResultMission + 1;
			OpenCamp((CampIndex == RTCampFinal && Data->CampaignChoice < 0) ? ERTCampScreen::Choice : ERTCampScreen::Briefing);
		}
		else
		{
			OpenCamp(ERTCampScreen::List);
		}
		return;
	}
	if (bMain)
	{
		// Тот же бой заново: через верфь, чтобы бой собрался с нуля
		const int32 Again = ResultMission;
		Match->ReturnToShipyard();
		StartCampaignBattle(Match, Again);
		return;
	}
	if (bYard)
	{
		UiClick();
		OpenCamp(ERTCampScreen::None);
		Match->ReturnToShipyard();
	}
}

void ARTHUD::DrawEnding(ARTMatch* Match)
{
	const float W = Canvas->ClipX, H = Canvas->ClipY;
	const float Pad = 16 * Ui;
	URTSave* Data = GetSave();
	APlayerController* PC = GetOwningPlayerController();
	const bool bOk = StateAge > 1.0 && CampAge > 0.5;
	const int32 EndIdx = FMath::Clamp(Data->CampaignEnding >= 0 ? Data->CampaignEnding : ResultChoice, 0, 1);
	FillBox(UiBox(0, 0, W, H), FLinearColor(0.f, 0.f, 0.f, 0.96f));

	float Y = H * 0.05f;
	Text(LOCTEXT("CampHudEndingHead", "КАМПАНИЯ ПРОЙДЕНА · КОНЦОВКА"), W / 2, Y, Mute, 0.95f, true, false, W - 2 * Pad);
	Y += LineH(0.95f) + 4 * Ui;
	Text(RTCampaign::EndingTitle(EndIdx).ToUpper(), W / 2, Y, Hazard, 2.2f, true, true, W - 2 * Pad);
	Y += LineH(2.2f, true) + 16 * Ui;

	const float BtnH = LineH(1.2f, true) + LineH(0.75f) + 24 * Ui;
	const float Bw = FMath::Min(420 * Ui, W * 0.32f);
	const FBox2D YardBox = UiBox(W / 2 - Bw / 2, H - Pad - BtnH, Bw, BtnH);
	bool bGo = MenuButton(YardBox, LOCTEXT("CampHudEndToYard", "НА ВЕРФЬ"), LOCTEXT("CampHudEndToYardSub", "Enter"), ColCampBack, true);

	const TArray<FRTLine>& Story = RTCampaign::Ending(EndIdx);
	const float ColW = FMath::Min(W * 0.7f, 1300 * Ui);
	const float Room = YardBox.Min.Y - 20 * Ui - Y;
	const float K = FitLines(Story, ColW, Room, 1.5f, EndIdx);
	const float Need = SpeakLines(Story, 0, 0, ColW, K, EndIdx, false);
	SpeakLines(Story, W / 2 - ColW / 2, Y + FMath::Max(0.f, (Room - Need) / 2), ColW, K, EndIdx, true);

	if (PC && (KeyHit(PC, EKeys::Enter) || KeyHit(PC, EKeys::SpaceBar) || KeyHit(PC, EKeys::Escape))) bGo = true;
	if (bGo && bOk)
	{
		UiClick();
		bShowEnding = false;
		OpenCamp(ERTCampScreen::None);
		Match->ReturnToShipyard();
	}
}

// ---------------------------------------------------------------- верфь

void ARTHUD::DrawShipyard(ARTMatch* Match)
{
	const float W = Canvas->ClipX, H = Canvas->ClipY;
	const float Pad = 16 * Ui;
	URTSave* Data = GetSave();
	APlayerController* PC = GetOwningPlayerController();
	const bool bReady = StateAge > 0.3; // клик «В верфь» не должен сразу нажать кнопку на верфи
	bool bGo = false;

	FillBox(UiBox(0, 0, W, H), ColShade);

	// Заголовок, статистика, лом
	float Y = H * 0.03f;
	Text(LOCTEXT("HudTitle", "РЖАВЫЙ ПРИЛИВ"), W / 2, Y, Bone, 2.f, true, true, W * 0.6f);
	Y += LineH(2.f, true);
	{
		// Кампания пройдена: рядом с подписью — маленький значок полученной концовки
		const FText YardSub = LOCTEXT("HudShipyard", "ВЕРФЬ · выбери машину");
		if (Data->CampaignEnding >= 0)
		{
			const FText Badge = FText::Format(LOCTEXT("CampHudBadge", "кампания пройдена · {0}"), RTCampaign::EndingTitle(FMath::Clamp(Data->CampaignEnding, 0, 1)));
			const float SubW = (float)Measure(YardSub, 0.95f).X;
			const float BadgeW = (float)Measure(Badge, 0.75f).X + 20 * Ui;
			const float SubX = W / 2 - (SubW + 16 * Ui + BadgeW) / 2;
			const float SubL = LineH(0.95f), BadgeH = LineH(0.75f) + 6 * Ui;
			Text(YardSub, SubX, Y, Mute, 0.95f);
			const FBox2D BadgeBox = UiBox(SubX + SubW + 16 * Ui, Y + (SubL - BadgeH) / 2, BadgeW, BadgeH);
			FillBox(BadgeBox, FLinearColor(0.3f, 0.18f, 0.01f, 0.85f));
			Frame(BadgeBox, Hazard, 1.5f * Ui);
			Text(Badge, BadgeBox.Min.X + 10 * Ui, BadgeBox.Min.Y + 3 * Ui, Hazard, 0.75f);
		}
		else
		{
			Text(YardSub, W / 2, Y, Mute, 0.95f, true);
		}
	}
	Y += LineH(0.95f) + 14 * Ui;
	Text(FText::Format(LOCTEXT("HudRecord", "Боёв {0} · побед {1}"), FText::AsNumber(Data->MatchesPlayed), FText::AsNumber(Data->Wins)), Pad, Pad, Mute, 0.85f);

	// Игра по сети: кнопка открывает отдельный экран. В сетевой игре на ней видно, кто ты и сколько игроков
	const ENetMode NetMode = GetNetMode();
	const bool bGuest = NetMode == NM_Client;
	{
		const float Nw = FMath::Min(250 * Ui, W * 0.19f);
		const float Nh = LineH(1.2f, true) + LineH(0.75f) + 14 * Ui;
		const FBox2D NetBox = UiBox(Pad, Pad + LineH(0.85f) + 6 * Ui, Nw, Nh);
		const FText Players = FText::Format(LOCTEXT("HudNetPlayers", "игроков: {0}"), FText::AsNumber(Match->HumanCount()));
		const FText NetLabel = NetMode == NM_Standalone ? LOCTEXT("HudNet", "ИГРА ПО СЕТИ") : bGuest ? LOCTEXT("HudNetGuest", "СЕТЬ: В ГОСТЯХ") : LOCTEXT("HudNetHost", "СЕТЬ: ТЫ ХОЗЯИН");
		const FText NetSub = NetMode == NM_Standalone ? LOCTEXT("HudNetSub", "с друзьями по Wi-Fi") : Players;
		if (MenuButton(NetBox, NetLabel, NetSub, FLinearColor(0.03f, 0.15f, 0.17f, 0.9f), true) && bReady)
		{
			UiClick();
			bNetScreen = true;
			if (JoinAddr.IsEmpty()) JoinAddr = Data->LastHost;
			LocalAddr = FindLocalAddress();
			return;
		}
	}
	if (NoticeT > 0 && !GNetNotice.IsEmpty()) Text(GNetNotice, W / 2, Y - 12 * Ui, Hazard, 0.9f, true, false, W * 0.5f);
	TextRight(FText::Format(LOCTEXT("HudScrap", "ЛОМ: {0}"), FText::AsNumber(Data->Scrap)), W - Pad, Pad, Hazard, 1.3f, true);

	// Карточки машин: полоски скорость / броня / урон относительно лучшей из трёх
	double TopSpeed = 1, TopHp = 1, TopDamage = 1;
	for (int32 I = 0; I < 3; ++I)
	{
		const FRTVehicleSpec& Sp = ARTKrab::Spec((ERTVehicleType)I);
		TopSpeed = FMath::Max(TopSpeed, Sp.MaxSpeed);
		TopHp = FMath::Max(TopHp, Sp.MaxHp);
		TopDamage = FMath::Max(TopDamage, Sp.Damage);
	}
	const float Gap = 18 * Ui;
	const float CardW = FMath::Min((W - 2 * Pad - 2 * Gap) / 3.f, 420 * Ui);
	const float RowW = CardW * 3 + Gap * 2;
	const float X0 = (W - RowW) / 2;
	const float LName = LineH(1.5f, true), LStat = LineH(0.85f), LRole = LineH(1.f, true);
	const float BarH = 8 * Ui;
	const float CardH = 14 * Ui + LName + 12 * Ui + 3 * (LStat + 3 * Ui + BarH + 12 * Ui) + 6 * Ui + LRole + 4 * Ui + LStat + 16 * Ui;
	const float CardY = FMath::Max(Y, H * 0.17f);
	for (int32 I = 0; I < 3; ++I)
	{
		const ERTVehicleType VType = (ERTVehicleType)I;
		const FRTVehicleSpec& Sp = ARTKrab::Spec(VType);
		const FBox2D Card = UiBox(X0 + I * (CardW + Gap), CardY, CardW, CardH);
		if (bReady && Hit(Card) && Selected != VType)
		{
			Selected = VType;
			UiClick();
		}
		const bool bSel = Selected == VType;
		const FLinearColor Accent = bSel ? Hazard : Bone;
		FillBox(Card, bSel ? FLinearColor(0.06f, 0.07f, 0.04f, 0.92f) : PanelBg);
		Frame(Card, bSel ? Hazard : FLinearColor(0.8f, 0.75f, 0.65f, 0.25f), (bSel ? 3.f : 1.5f) * Ui);

		const float Cx = Card.Min.X + 16 * Ui, Cw = CardW - 32 * Ui;
		float Cy = Card.Min.Y + 14 * Ui;
		TextRight(FText::AsNumber(I + 1), Card.Max.X - 12 * Ui, Cy, Mute, 0.85f); // клавиша 1 / 2 / 3
		Text(Sp.Name.ToUpper(), Cx, Cy, Accent, 1.5f, false, true, Cw - 24 * Ui);
		Cy += LName + 12 * Ui;

		struct FStat { FText Label; double Value; double Top; FText Shown; };
		const FStat Stats[3] = {
			{ LOCTEXT("HudStatSpeed", "скорость"), Sp.MaxSpeed, TopSpeed, FText::Format(LOCTEXT("HudKmh", "{0} км/ч"), FText::AsNumber(FMath::RoundToInt(Sp.MaxSpeed * 3.6))) },
			{ LOCTEXT("HudStatArmor", "броня"), Sp.MaxHp, TopHp, FText::AsNumber(FMath::RoundToInt(Sp.MaxHp)) },
			{ LOCTEXT("HudStatDamage", "урон"), Sp.Damage, TopDamage, FText::AsNumber(FMath::RoundToInt(Sp.Damage)) },
		};
		for (const FStat& St : Stats)
		{
			Text(St.Label, Cx, Cy, Mute, 0.85f);
			TextRight(St.Shown, Cx + Cw, Cy, Bone, 0.85f);
			Cy += LStat + 3 * Ui;
			Bar(Cx, Cy, Cw, BarH, St.Value / St.Top, Accent);
			Cy += BarH + 12 * Ui;
		}
		Cy += 6 * Ui;
		FText Role, Hint;
		UiVehicleRole(VType, Role, Hint);
		Text(Role, Cx, Cy, Accent, 1.f, false, true, Cw);
		Cy += LRole + 4 * Ui;
		Text(Hint, Cx, Cy, Bone, 0.85f, false, false, Cw);
	}

	// Кнопки: улучшение брони и «В бой»
	const float BtnH = LineH(1.2f, true) + LineH(0.75f) + 24 * Ui;
	const float BtnY = CardY + CardH + 20 * Ui;
	const int32 ArmorLvl = Data->ArmorLevel;
	const int32 Cost = Data->NextArmorCost();
	const bool bCanBuy = Cost > 0 && Data->Scrap >= Cost;
	const FText UpLabel = Cost > 0
		? FText::Format(LOCTEXT("HudArmorBuy", "БРОНЯ +20 % · ур. {0}/3 · цена {1} лома"), FText::AsNumber(ArmorLvl), FText::AsNumber(Cost))
		: FText::Format(LOCTEXT("HudArmorMax", "БРОНЯ · ур. {0}/3 · максимум"), FText::AsNumber(ArmorLvl));
	const FText UpSub = Cost <= 0
		? FText::Format(LOCTEXT("HudArmorNowMax", "прочность всех машин +{0} %"), FText::AsNumber(ArmorLvl * 20))
		: bCanBuy
			? FText::Format(LOCTEXT("HudArmorNow", "сейчас +{0} % · клавиша U"), FText::AsNumber(ArmorLvl * 20))
			: FText::Format(LOCTEXT("HudArmorLack", "не хватает {0} лома · сейчас +{1} %"), FText::AsNumber(Cost - Data->Scrap), FText::AsNumber(ArmorLvl * 20));
	// Один на телефоне — в ряду ещё кнопка «Кампания»: броня | кампания | в бой. По сети кампании нет
	const bool bSolo = NetMode == NM_Standalone;
	const FBox2D UpBox = UiBox(X0, BtnY, RowW * (bSolo ? 0.42f : 0.6f), BtnH);
	if (MenuButton(UpBox, UpLabel, UpSub, FLinearColor(0.03f, 0.15f, 0.17f, 0.9f), bCanBuy) && bReady) BuyArmor();

	if (bSolo)
	{
		const int32 CampTotal = RTCampaign::Missions().Num();
		const int32 CampNext = FMath::Max(0, Data->CampaignNext);
		const FText CampSub = CampNext >= CampTotal
			? LOCTEXT("CampHudBtnDone", "пройдена")
			: FText::Format(LOCTEXT("CampHudBtnSub", "бой {0} из {1}"), FText::AsNumber(CampNext + 1), FText::AsNumber(CampTotal));
		const FBox2D CampBox = UiBox(X0 + RowW * 0.45f, BtnY, RowW * 0.26f, BtnH);
		const bool bCamp = MenuButton(CampBox, LOCTEXT("CampHudBtn", "КАМПАНИЯ"), CampSub, ColCampMain, true);
		Frame(CampBox, Hazard, 3.f * Ui);
		if (bCamp && bReady)
		{
			UiClick();
			OpenCamp(ERTCampScreen::List);
			return;
		}
	}

	const FBox2D GoBox = bSolo ? UiBox(X0 + RowW * 0.74f, BtnY, RowW * 0.26f, BtnH) : UiBox(X0 + RowW * 0.63f, BtnY, RowW * 0.37f, BtnH);
	// По сети бой начинает хозяин игры — сразу у всех
	if (bGuest) MenuButton(GoBox, LOCTEXT("HudWaitHost", "ЖДЁМ ХОЗЯИНА"), LOCTEXT("HudWaitHostSub", "бой начнёт тот, кто создал игру"), FLinearColor(0.63f, 0.13f, 0.03f, 0.9f), false);
	else if (MenuButton(GoBox, LOCTEXT("HudGo", "В БОЙ"), NetMode == NM_Standalone ? LOCTEXT("HudGoSub", "Enter") : LOCTEXT("HudGoSubNet", "начать у всех игроков"), FLinearColor(0.63f, 0.13f, 0.03f, 0.9f), true) && bReady) bGo = true;

	// Как играть
	float Hy = FMath::Max(BtnY + BtnH + 16 * Ui, H - Pad - 3 * LineH(0.8f) - 8 * Ui);
	const float MaxW = W - 2 * Pad;
	Text(FText::Format(LOCTEXT("HudGoal2", "Цель: набрать больше очков за {0} минут. Очки дают маяки (1 в секунду), ящики с грузом (+25) и подбитые враги (+5). Вода меняет карту: следи, где будет сухо."),
		FText::AsNumber(FMath::RoundToInt(ARTMatch::MatchLength / 60)), FText::AsNumber(FMath::RoundToInt(ARTMatch::ScoreToWin))), W / 2, Hy, Bone, 0.8f, true, false, MaxW);
	Hy += LineH(0.8f) + 4 * Ui;
	Text(LOCTEXT("HudHowPhone", "Телефон: слева — ехать, справа — обзор, кнопки ОГОНЬ · ПРИЦЕЛ · ВИД"), W / 2, Hy, Mute, 0.8f, true, false, MaxW);
	Hy += LineH(0.8f) + 4 * Ui;
	Text(LOCTEXT("HudHowKeys", "Клавиатура: W A S D — ехать, стрелки — обзор, пробел — огонь, Shift — прицел, V — из люка · на верфи 1 2 3 — машина, U — броня, Enter — в бой"), W / 2, Hy, Mute, 0.8f, true, false, MaxW);

	// Клавиатура для проверки на ноутбуке
	if (PC && bReady)
	{
		const FKey Digits[3] = { EKeys::One, EKeys::Two, EKeys::Three };
		for (int32 I = 0; I < 3; ++I)
		{
			if (KeyHit(PC, Digits[I]) && Selected != (ERTVehicleType)I)
			{
				Selected = (ERTVehicleType)I;
				UiClick();
			}
		}
		if (KeyHit(PC, EKeys::U)) BuyArmor();
		if ((KeyHit(PC, EKeys::Enter) || KeyHit(PC, EKeys::SpaceBar)) && !bGuest) bGo = true;
	}
	if (bGo) StartBattle(Match);
}

// ---------------------------------------------------------------- игра по сети

FString ARTHUD::FindLocalAddress()
{
	ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (!Sockets) return FString();
	auto Usable = [](const FString& A)
	{
		// Нужен обычный адрес домашней сети: без IPv6, без «самого себя» и без адреса «сети нет»
		return !A.IsEmpty() && !A.Contains(TEXT(":")) && !A.StartsWith(TEXT("127.")) && !A.StartsWith(TEXT("169.254.")) && A != TEXT("0.0.0.0");
	};
	TArray<FString> Found;
	TArray<TSharedPtr<FInternetAddr>> All;
	if (Sockets->GetLocalAdapterAddresses(All))
	{
		for (const TSharedPtr<FInternetAddr>& Addr : All)
		{
			const FString A = Addr.IsValid() ? Addr->ToString(false) : FString();
			if (Usable(A) && Found.Num() < 3) Found.AddUnique(A);
		}
	}
	if (Found.Num() == 0)
	{
		bool bCanBind = false;
		const FString A = Sockets->GetLocalHostAddr(*GLog, bCanBind)->ToString(false);
		if (Usable(A)) Found.Add(A);
	}
	return FString::Join(Found, TEXT("  или  "));
}

void ARTHUD::HostGame()
{
	// Тот же уровень, но открытый для подключений (порт 7777): этот телефон становится сервером игры
	GNetNotice = FText();
	UGameplayStatics::OpenLevel(this, FName(RTMapPath), true, TEXT("listen"));
}

void ARTHUD::JoinGame()
{
	const FString Addr = JoinAddr.TrimStartAndEnd();
	APlayerController* PC = GetOwningPlayerController();
	if (Addr.IsEmpty() || !PC) return;
	URTSave* Data = GetSave();
	Data->LastHost = Addr;
	StoreSave();
	GNetJoinAddr = Addr;
	GNetJoinStart = FPlatformTime::Seconds();
	GNetNotice = FText();
	PC->ClientTravel(Addr, TRAVEL_Absolute);
}

void ARTHUD::LeaveNet()
{
	// Обычная игра на одном телефоне: уровень заново, без сети
	GNetWasClient = false;
	GNetJoinAddr.Reset();
	UGameplayStatics::OpenLevel(this, FName(RTMapPath), true);
}

void ARTHUD::DrawNet(ARTMatch* Match)
{
	const float W = Canvas->ClipX, H = Canvas->ClipY;
	const float Pad = 16 * Ui;
	APlayerController* PC = GetOwningPlayerController();
	const ENetMode NetMode = GetNetMode();
	const FLinearColor Teal(0.03f, 0.15f, 0.17f, 0.9f), Red(0.63f, 0.13f, 0.03f, 0.9f);
	FillBox(UiBox(0, 0, W, H), FLinearColor(0.004f, 0.012f, 0.014f, 0.94f));

	float Y = H * 0.03f;
	Text(LOCTEXT("NetTitle", "ИГРА ПО СЕТИ"), W / 2, Y, Bone, 2.f, true, true, W * 0.6f);
	Y += LineH(2.f, true) + 2 * Ui;
	Text(LOCTEXT("NetHow", "Все телефоны — в одной сети Wi-Fi. Или один раздаёт точку доступа, а остальные к ней подключены."), W / 2, Y, Mute, 0.85f, true, false, W - 2 * Pad);
	Y += LineH(0.85f) + 14 * Ui;

	const float BtnH = LineH(1.2f, true) + LineH(0.75f) + 24 * Ui;
	const FBox2D BackBox = UiBox(Pad, H - Pad - BtnH, FMath::Min(260 * Ui, W * 0.3f), BtnH);
	const bool bBack = MenuButton(BackBox, LOCTEXT("NetBack", "НАЗАД"), LOCTEXT("NetBackSub", "на верфь"), Teal, true);
	const float ColW = W / 2 - Pad * 1.5f;
	const float Lx = Pad, Rx = W / 2 + Pad * 0.5f;

	// Уже в сетевой игре: кто мы и как выйти
	if (NetMode != NM_Standalone)
	{
		const bool bGuest = NetMode == NM_Client;
		Text(bGuest ? LOCTEXT("NetGuest", "Ты в гостях: подключён к чужой игре") : LOCTEXT("NetHost", "Ты хозяин игры: остальные подключаются к тебе"), W / 2, Y, Ready, 1.2f, true, true, W - 2 * Pad);
		Y += LineH(1.2f, true) + 8 * Ui;
		if (!bGuest)
		{
			Text(FText::Format(LOCTEXT("NetYourAddr", "Твой адрес: {0}"), FText::FromString(LocalAddr.IsEmpty() ? TEXT("не найден — проверь Wi-Fi") : LocalAddr)), W / 2, Y, Hazard, 1.5f, true, true, W - 2 * Pad);
			Y += LineH(1.5f, true) + 4 * Ui;
			Text(LOCTEXT("NetYourAddrHint", "Его набирают остальные игроки: «Игра по сети» → «Подключиться»"), W / 2, Y, Mute, 0.85f, true, false, W - 2 * Pad);
			Y += LineH(0.85f) + 8 * Ui;
		}
		Text(FText::Format(LOCTEXT("NetCount", "Игроков сейчас: {0}. Команды делятся поровну, свободные места занимают боты."), FText::AsNumber(Match->HumanCount())), W / 2, Y, Bone, 0.95f, true, false, W - 2 * Pad);
		Y += LineH(0.95f) + 20 * Ui;
		const FBox2D LeaveBox = UiBox(W / 2 - ColW / 2, Y, ColW, BtnH);
		if (MenuButton(LeaveBox, LOCTEXT("NetLeave", "ВЫЙТИ ИЗ СЕТЕВОЙ ИГРЫ"), bGuest ? LOCTEXT("NetLeaveSubGuest", "играть одному") : LOCTEXT("NetLeaveSubHost", "гостей отключит"), Red, true) && StateAge > 0.3)
		{
			UiClick();
			LeaveNet();
			return;
		}
		if (bBack || (PC && KeyHit(PC, EKeys::Escape))) { UiClick(); bNetScreen = false; }
		return;
	}

	// Идёт подключение: ждём ответа хозяина
	if (!GNetJoinAddr.IsEmpty())
	{
		const int32 Left = FMath::Max(0, FMath::CeilToInt(RTJoinTimeout - (FPlatformTime::Seconds() - GNetJoinStart)));
		Text(FText::Format(LOCTEXT("NetJoining", "Подключаюсь к {0}…"), FText::FromString(GNetJoinAddr)), W / 2, H * 0.4f, Hazard, 1.5f, true, true, W - 2 * Pad);
		Text(FText::Format(LOCTEXT("NetJoiningLeft", "жду ответа ещё {0} с"), FText::AsNumber(Left)), W / 2, H * 0.4f + LineH(1.5f, true) + 6 * Ui, Mute, 0.9f, true);
		if (bBack)
		{
			UiClick();
			if (GEngine) GEngine->CancelAllPending();
			GNetJoinAddr.Reset();
		}
		return;
	}

	// Слева — создать игру
	float Ly = Y;
	Text(LOCTEXT("NetStep1", "1. СОЗДАТЬ ИГРУ"), Lx, Ly, Bone, 1.2f, false, true, ColW);
	Ly += LineH(1.2f, true) + 6 * Ui;
	Text(LOCTEXT("NetStep1Hint", "Ты хозяин: друзья подключаются к тебе, бой начинаешь ты."), Lx, Ly, Mute, 0.85f, false, false, ColW);
	Ly += LineH(0.85f) + 12 * Ui;
	if (MenuButton(UiBox(Lx, Ly, ColW, BtnH), LOCTEXT("NetCreate", "СОЗДАТЬ ИГРУ"), LOCTEXT("NetCreateSub", "этот телефон станет главным"), Red, true) && StateAge > 0.3)
	{
		UiClick();
		bNetScreen = false;
		HostGame();
		return;
	}
	Ly += BtnH + 14 * Ui;
	Text(FText::Format(LOCTEXT("NetYourAddr", "Твой адрес: {0}"), FText::FromString(LocalAddr.IsEmpty() ? TEXT("не найден — проверь Wi-Fi") : LocalAddr)), Lx, Ly, Hazard, 1.1f, false, true, ColW);
	Ly += LineH(1.1f, true) + 4 * Ui;
	Text(LOCTEXT("NetAddrHint", "Этот адрес друзья набирают у себя справа."), Lx, Ly, Mute, 0.85f, false, false, ColW);

	// Справа — подключиться: поле адреса и кнопки с цифрами
	float Ry = Y;
	Text(LOCTEXT("NetStep2", "2. ПОДКЛЮЧИТЬСЯ К ИГРЕ ДРУГА"), Rx, Ry, Bone, 1.2f, false, true, ColW);
	Ry += LineH(1.2f, true) + 6 * Ui;
	const float Gap = 6 * Ui;
	const float Unit = (H - Pad - Ry - Gap * 5) / 6.2f; // поле, четыре ряда цифр и кнопка «Подключиться»
	const FBox2D Field = UiBox(Rx, Ry, ColW, Unit);
	FillBox(Field, FLinearColor(0.f, 0.f, 0.f, 0.6f));
	Frame(Field, FLinearColor(0.85f, 0.8f, 0.7f, 0.75f), 2.f * Ui);
	const bool bEmpty = JoinAddr.IsEmpty();
	Text(bEmpty ? LOCTEXT("NetFieldHint", "адрес хозяина, например 192.168.1.5") : FText::FromString(JoinAddr), Rx + ColW / 2, Field.GetCenter().Y - LineH(bEmpty ? 0.85f : 1.4f, !bEmpty) / 2,
		bEmpty ? Mute : Hazard, bEmpty ? 0.85f : 1.4f, true, !bEmpty, ColW - 20 * Ui);
	Ry += Unit + Gap;

	static const TCHAR* const Keys[12] = { TEXT("1"), TEXT("2"), TEXT("3"), TEXT("4"), TEXT("5"), TEXT("6"), TEXT("7"), TEXT("8"), TEXT("9"), TEXT("."), TEXT("0"), TEXT("<") };
	const float Kw = (ColW - 2 * Gap) / 3;
	FString Typed;
	bool bErase = false;
	for (int32 I = 0; I < 12; ++I)
	{
		const FBox2D Key = UiBox(Rx + (I % 3) * (Kw + Gap), Ry + (I / 3) * (Unit + Gap), Kw, Unit);
		FillBox(Key, Teal);
		Frame(Key, FLinearColor(0.85f, 0.8f, 0.7f, 0.5f), 1.5f * Ui);
		Text(I == 11 ? LOCTEXT("NetErase", "стереть") : FText::FromString(Keys[I]), Key.GetCenter().X, Key.GetCenter().Y - LineH(I == 11 ? 0.9f : 1.4f, I != 11) / 2, Bone, I == 11 ? 0.9f : 1.4f, true, I != 11, Kw - 8 * Ui);
		if (!Hit(Key)) continue;
		if (I == 11) bErase = true;
		else Typed = Keys[I];
	}
	Ry += 4 * (Unit + Gap);

	// Клавиатура ноутбука — для проверки в эмуляторе
	bool bJoin = false;
	if (PC)
	{
		static const FKey Digits[10] = { EKeys::Zero, EKeys::One, EKeys::Two, EKeys::Three, EKeys::Four, EKeys::Five, EKeys::Six, EKeys::Seven, EKeys::Eight, EKeys::Nine };
		for (int32 I = 0; I < 10; ++I)
		{
			if (KeyHit(PC, Digits[I])) Typed = FString::FromInt(I);
		}
		if (KeyHit(PC, EKeys::Period)) Typed = TEXT(".");
		if (KeyHit(PC, EKeys::BackSpace)) bErase = true;
		if (KeyHit(PC, EKeys::Enter)) bJoin = true;
	}
	if (bErase && !JoinAddr.IsEmpty()) { JoinAddr.LeftChopInline(1); UiClick(); }
	if (!Typed.IsEmpty() && JoinAddr.Len() < 15) { JoinAddr += Typed; UiClick(); }

	const bool bCanJoin = JoinAddr.Len() >= 7;
	if (MenuButton(UiBox(Rx, Ry, ColW, Unit * 1.2f), LOCTEXT("NetJoin", "ПОДКЛЮЧИТЬСЯ"), FText::GetEmpty(), Red, bCanJoin)) bJoin = true;
	if (bJoin && bCanJoin && StateAge > 0.3)
	{
		UiClick();
		JoinGame();
		return;
	}
	if (bBack || (PC && KeyHit(PC, EKeys::Escape))) { UiClick(); bNetScreen = false; }
}

// ---------------------------------------------------------------- итог боя

void ARTHUD::DrawResult(ARTMatch* Match)
{
	const float W = Canvas->ClipX, H = Canvas->ClipY;
	const float Pad = 16 * Ui;
	URTSave* Data = GetSave();
	const bool bReady = StateAge > 1.0; // палец, стрелявший в последнюю секунду, не жмёт кнопку сам
	FillBox(UiBox(0, 0, W, H), ColShade);

	FText Title = LOCTEXT("HudDraw", "НИЧЬЯ");
	FLinearColor TitleCol = Hazard;
	if (Match->Winner == My) { Title = LOCTEXT("HudWin", "ПОБЕДА"); TitleCol = Ready; }
	else if (Match->Winner >= 0) { Title = LOCTEXT("HudLose", "ПОРАЖЕНИЕ"); TitleCol = FLinearColor(0.9f, 0.2f, 0.08f); }

	float Y = H * 0.07f;
	Text(Title, W / 2, Y, TitleCol, 3.f, true, true, W - 2 * Pad);
	Y += LineH(3.f, true) + 4 * Ui;
	Text(FText::Format(LOCTEXT("HudFinalScore", "МЫ {0} : {1} ОНИ"), FText::AsNumber(FMath::FloorToInt(Match->Score[My])), FText::AsNumber(FMath::FloorToInt(Match->Score[1 - My]))),
		W / 2, Y, Bone, 1.5f, true, true);
	Y += LineH(1.5f, true) + 16 * Ui;
	const FText Lines[4] = {
		FText::Format(LOCTEXT("HudKills", "Уничтожено врагов: {0}"), FText::AsNumber(Match->Kills)),
		FText::Format(LOCTEXT("HudDeaths", "Потеряно машин: {0}"), FText::AsNumber(Match->Deaths)),
		FText::Format(LOCTEXT("HudCaptured", "Захвачено маяков: {0}"), FText::AsNumber(Match->BeaconsCaptured)),
		FText::Format(LOCTEXT("HudCrates", "Забрано груза: {0}"), FText::AsNumber(Match->CratesTaken)),
	};
	for (const FText& L : Lines)
	{
		Text(L, W / 2, Y, Bone, 1.05f, true);
		Y += LineH(1.05f) + 6 * Ui;
	}
	Y += 10 * Ui;
	Text(FText::Format(LOCTEXT("HudScrapEarned", "ЛОМ +{0}"), FText::AsNumber(Match->ScrapEarned)), W / 2, Y, Hazard, 2.f, true, true);
	Y += LineH(2.f, true);
	Text(FText::Format(LOCTEXT("HudScrapTotal", "Всего лома: {0} · боёв {1}, побед {2}"), FText::AsNumber(Data->Scrap), FText::AsNumber(Data->MatchesPlayed), FText::AsNumber(Data->Wins)),
		W / 2, Y, Mute, 0.9f, true);
	Y += LineH(0.9f) + 20 * Ui;

	const float Bw = FMath::Min(380 * Ui, W * 0.5f);
	const float Bh = LineH(1.2f, true) + LineH(0.75f) + 24 * Ui;
	const FBox2D Btn = UiBox(W / 2 - Bw / 2, FMath::Min(Y, H - Bh - Pad), Bw, Bh);
	// По сети на верфь всех возвращает хозяин игры
	const bool bGuest = GetNetMode() == NM_Client;
	bool bGo = bGuest
		? (MenuButton(Btn, LOCTEXT("HudWaitHost", "ЖДЁМ ХОЗЯИНА"), LOCTEXT("HudWaitHostBack", "на верфь всех вернёт тот, кто создал игру"), FLinearColor(0.03f, 0.15f, 0.17f, 0.9f), false), false)
		: MenuButton(Btn, LOCTEXT("HudToShipyard", "В ВЕРФЬ"), LOCTEXT("HudToShipyardSub", "улучшить броню и выбрать машину · Enter"), FLinearColor(0.03f, 0.15f, 0.17f, 0.9f), bReady);
	APlayerController* PC = GetOwningPlayerController();
	if (PC && !bGuest && (KeyHit(PC, EKeys::Enter) || KeyHit(PC, EKeys::SpaceBar))) bGo = true;
	if (bGo && bReady)
	{
		UiClick();
		Match->ReturnToShipyard();
	}
}

// ---------------------------------------------------------------- бой

void ARTHUD::DrawScope()
{
	const float W = Canvas->ClipX, H = Canvas->ClipY;
	const FVector2D C(W / 2, H / 2);
	const float R = FMath::Min(H * 0.42f, W * 0.4f);
	const FLinearColor Black(0.f, 0.f, 0.f, 1.f);
	// Чёрная рамка оптики: полосы слева и справа от круга
	const int32 Strips = 160;
	for (int32 I = 0; I < Strips; ++I)
	{
		const float Y0 = H * I / Strips, Y1 = H * (I + 1) / Strips;
		const float Dy = FMath::Abs((Y0 + Y1) / 2 - C.Y);
		const float Half = Dy < R ? FMath::Sqrt(R * R - Dy * Dy) : 0.f;
		Canvas->K2_DrawTexture(nullptr, FVector2D(0, Y0), FVector2D(C.X - Half, Y1 - Y0 + 1), FVector2D::ZeroVector, FVector2D::UnitVector, Black);
		Canvas->K2_DrawTexture(nullptr, FVector2D(C.X + Half, Y0), FVector2D(W - C.X - Half, Y1 - Y0 + 1), FVector2D::ZeroVector, FVector2D::UnitVector, Black);
	}
	Circle(C, R, FLinearColor(0, 0, 0, 0.8f), 6.f);
	const FLinearColor Ret(0.02f, 0.025f, 0.02f, 0.9f);
	DrawLine(C.X - R, C.Y, C.X + R, C.Y, Ret, 2.f);
	DrawLine(C.X, C.Y, C.X, C.Y + R, Ret, 2.f);
	for (int32 K = 1; K <= 4; ++K) DrawLine(C.X - 8, C.Y + K * 22, C.X + 8, C.Y + K * 22, Ret, 2.f);
}

void ARTHUD::DrawTouch(ARTKrab* Tank)
{
	const FRTTouchLayout L = FRTTouchLayout::For(FVector2D(Canvas->ClipX, Canvas->ClipY));
	const float Lh = LineH(0.9f);
	auto Button = [this, Lh](const FBox2D& B, const FText& S, const FLinearColor& Col)
	{
		const FVector2D C = B.GetCenter();
		const float R = B.GetSize().X / 2;
		Disc(C, R, Col);
		Circle(C, R, FLinearColor(0.8f, 0.75f, 0.65f, 0.5f), 2.f);
		Text(S, C.X, C.Y - Lh / 2, Bone, 0.9f, true, false, B.GetSize().X - 8 * Ui);
	};
	Button(L.Fire, LOCTEXT("Fire", "ОГОНЬ"), FLinearColor(0.63f, 0.13f, 0.03f, 0.55f));
	Button(L.Scope, LOCTEXT("ScopeBtn", "ПРИЦЕЛ"), PanelBg);
	Button(L.View, LOCTEXT("ViewBtn", "ВИД"), PanelBg);
	if (Tank->StickOrigin)
	{
		const FVector2D O = *Tank->StickOrigin;
		Circle(O, L.StickRadius, FLinearColor(0.8f, 0.75f, 0.65f, 0.45f), 2.f);
		FVector2D D = Tank->StickPoint - O;
		if (D.Size() > L.StickRadius) D = D.GetSafeNormal() * L.StickRadius;
		Circle(O + D, L.StickRadius * 0.38f, FLinearColor(0.8f, 0.75f, 0.65f, 0.8f), 4.f);
	}
	else
	{
		Text(LOCTEXT("DriveHint", "ЕХАТЬ"), Canvas->ClipX * 0.15f, Canvas->ClipY * 0.78f, FLinearColor(0.8f, 0.75f, 0.65f, 0.6f), 0.9f, true);
	}
	// Отладочная кнопка смены фазы — только с ключом -RTDebug или -RTShots
	if (bDebug)
	{
		Panel(L.Skip.Min.X, L.Skip.Min.Y, L.Skip.GetSize().X, L.Skip.GetSize().Y);
		Text(LOCTEXT("Skip", "Фаза ›"), L.Skip.GetCenter().X, L.Skip.GetCenter().Y - LineH(0.85f) / 2, Bone, 0.85f, true);
	}
}

void ARTHUD::DrawScoreboard(ARTMatch* Match)
{
	const float W = Canvas->ClipX;
	const float Pad = 16 * Ui;
	const float Pw = FMath::Min(360 * Ui, W * 0.34f);
	const float L1 = LineH(1.3f, true), L2 = LineH(1.f, true);
	const float Bh = 5 * Ui;
	const float Ph = 8 * Ui + L1 + 2 * Ui + L2 + 8 * Ui + Bh + 10 * Ui;
	const float Px = W / 2 - Pw / 2, Py = Pad;
	Panel(Px, Py, Pw, Ph);

	// Таймер: последние 30 секунд — жёлтым
	float Y = Py + 8 * Ui;
	Text(UiTimer(Match->TimeLeft), W / 2, Y, Match->TimeLeft < 30 ? Hazard : Bone, 1.3f, true, true);
	Y += L1 + 2 * Ui;

	// Счёт: «МЫ 123 : 98 ОНИ»
	TextRight(FText::Format(LOCTEXT("HudUs", "МЫ {0}"), FText::AsNumber(FMath::FloorToInt(Match->Score[My]))), W / 2 - 12 * Ui, Y, ColOurs, 1.f, true);
	Text(FText::FromString(TEXT(":")), W / 2, Y, Bone, 1.f, true, true);
	Text(FText::Format(LOCTEXT("HudThem", "{0} ОНИ"), FText::AsNumber(FMath::FloorToInt(Match->Score[1 - My]))), W / 2 + 12 * Ui, Y, ColTheirs, 1.f, false, true);
	Y += L2 + 8 * Ui;

	// Полоса до победы: наша растёт от середины влево, их — вправо
	const float Half = Pw / 2 - 14 * Ui;
	// Порог этого боя: в кампании свой
	const double WinAt = FMath::Max(1.0, Match->WinScore);
	const float Ko = (float)FMath::Clamp(Match->Score[My] / WinAt, 0.0, 1.0);
	const float Kt = (float)FMath::Clamp(Match->Score[1 - My] / WinAt, 0.0, 1.0);
	FillBox(UiBox(W / 2 - Half, Y, Half * 2, Bh), FLinearColor(0.f, 0.f, 0.f, 0.55f));
	FillBox(UiBox(W / 2 - Half * Ko, Y, Half * Ko, Bh), ColOurs);
	FillBox(UiBox(W / 2, Y, Half * Kt, Bh), ColTheirs);
	DrawLine(W / 2, Y - 3 * Ui, W / 2, Y + Bh + 3 * Ui, Bone, 1.5f * Ui);

	// Маяки под табло: цвет — чей маяк, дуга — ход захвата, волна — маяк под водой
	const float R = 20 * Ui;
	const float Cy = Py + Ph + 12 * Ui + R;
	const int32 N = Match->Beacons.Num();
	const float LetterH = LineH(1.f, true);
	for (int32 I = 0; I < N; ++I)
	{
		const FRTBeacon& B = Match->Beacons[I];
		const FVector2D C(W / 2 + (I - (N - 1) / 2.f) * R * 3.4f, Cy);
		// «Наш» — маяк команды игрока этого устройства; шкала захвата: плюс — к нам
		const FLinearColor Col = UiOwnerColor(B.Owner < 0 ? -1 : B.Owner == My ? 0 : 1);
		const double Cap = My == 0 ? B.Capture : -B.Capture;
		Disc(C, R, FLinearColor(0.01f, 0.02f, 0.02f, 0.85f));
		Circle(C, R, Col, 3.f * Ui);
		const bool bSettled = B.Owner >= 0 && FMath::Abs(B.Capture) >= 0.999;
		if (!bSettled && FMath::Abs(Cap) > 0.01)
		{
			Circle(C, R + 5 * Ui, Cap > 0 ? ColOurs : ColTheirs, 3.f * Ui, 0.f, FMath::Min(1.f, (float)FMath::Abs(Cap)));
		}
		Text(UiLetter(B.Name), C.X, C.Y - LetterH / 2, Col, 1.f, true, true);
		if (B.bFlooded) Wave(FVector2D(C.X, C.Y + R + 10 * Ui), R * 1.6f, ColWater);
	}

	// Кампания: цель боя короткой строкой под маяками
	const FText GoalNow = Match->Mission >= 0 ? CampGoalNow(Match) : FText::GetEmpty();
	if (!GoalNow.IsEmpty())
	{
		const float Gy = Cy + R + 18 * Ui;
		const float Gl = LineH(0.85f);
		const float Gw = FMath::Min((float)Measure(GoalNow, 0.85f).X + 24 * Ui, Pw);
		Panel(W / 2 - Gw / 2, Gy, Gw, Gl + 8 * Ui);
		Text(GoalNow, W / 2, Gy + 4 * Ui, Hazard, 0.85f, true, false, Gw - 16 * Ui);
	}
}

void ARTHUD::DrawMarkers(ARTKrab* Tank, ARTTide* Tide, ARTMatch* Match)
{
	APlayerController* PC = GetOwningPlayerController();
	if (!PC) return;
	const float W = Canvas->ClipX, H = Canvas->ClipY;
	const FVector Me = Tank->GetActorLocation();

	// Полоски прочности над машинами в кадре: свои зелёные, чужие красные
	for (TActorIterator<ARTKrab> It(GetWorld()); It; ++It)
	{
		const ARTKrab* V = *It;
		if (V == Tank || !V->bAlive || !V->HasActorBegunPlay() || V->IsHidden()) continue;
		if (FVector::Dist(V->GetActorLocation(), Me) / RT::M > 320) continue;
		FVector2D P = FVector2D::ZeroVector;
		if (!PC->ProjectWorldLocationToScreen(V->CenterUE() + FVector(0, 0, 3 * RT::M), P)) continue;
		if (P.X < 0 || P.X > W || P.Y < 0 || P.Y > H) continue;
		const float Bw = 60 * Ui, Bh = 7 * Ui;
		const double K = V->Hp / FMath::Max(1.0, V->MaxHp());
		FillBox(UiBox(P.X - Bw / 2 - Ui, P.Y - Ui, Bw + 2 * Ui, Bh + 2 * Ui), FLinearColor(0.f, 0.f, 0.f, 0.6f));
		FillBox(UiBox(P.X - Bw / 2, P.Y, Bw * (float)FMath::Clamp(K, 0.0, 1.0), Bh), V->Team == Tank->Team ? ColOurs : ColTheirs);
	}

	// Маяки в мире: буква и расстояние; за краем экрана — прижаты к краю
	const float LetterH = LineH(0.8f, true);
	for (const FRTBeacon& B : Match->Beacons)
	{
		const double Base = FMath::Max(RT::GroundHeight(B.X, B.Z), Tide->Level());
		const FVector Spot = RT::ToUE(B.X, Base + 8, B.Z);
		FVector2D P = FVector2D::ZeroVector;
		const bool bOnScreen = ScreenPoint(Spot, P, 44 * Ui);
		const FLinearColor Col = UiOwnerColor(B.Owner < 0 ? -1 : B.Owner == My ? 0 : 1);
		const float R = (bOnScreen ? 15.f : 12.f) * Ui;
		Disc(P, R, FLinearColor(0.01f, 0.02f, 0.02f, 0.75f));
		Circle(P, R, Col, 2.5f * Ui);
		Text(UiLetter(B.Name), P.X, P.Y - LetterH / 2, Col, 0.8f, true, true);
		const int32 Dm = FMath::RoundToInt(FVector::Dist2D(Spot, Me) / RT::M);
		Text(FText::Format(LOCTEXT("HudDist", "{0} м"), FText::AsNumber(Dm)), P.X, P.Y + R + 2 * Ui, Bone, 0.75f, true);
	}

	// Ящики с грузом: жёлтый ромб и расстояние
	for (const FRTCrate& Cr : Match->Crates)
	{
		if (!Cr.bActive) continue;
		const double Base = FMath::Max(RT::GroundHeight(Cr.X, Cr.Z), Tide->Level());
		const FVector Spot = RT::ToUE(Cr.X, Base + 5, Cr.Z);
		FVector2D P = FVector2D::ZeroVector;
		const bool bOnScreen = ScreenPoint(Spot, P, 44 * Ui);
		const float R = (bOnScreen ? 11.f : 9.f) * Ui;
		const FVector2D Pts[5] = { P + FVector2D(0, -R), P + FVector2D(R, 0), P + FVector2D(0, R), P + FVector2D(-R, 0), P + FVector2D(0, -R) };
		for (int32 K = 0; K < 4; ++K) DrawLine(Pts[K].X, Pts[K].Y, Pts[K + 1].X, Pts[K + 1].Y, Hazard, 3.f * Ui);
		const int32 Dm = FMath::RoundToInt(FVector::Dist2D(Spot, Me) / RT::M);
		Text(FText::Format(LOCTEXT("HudCrateDist", "груз {0} м"), FText::AsNumber(Dm)), P.X, P.Y + R + 2 * Ui, Hazard, 0.75f, true);
	}
}

void ARTHUD::DrawFeed(float Top)
{
	const float W = Canvas->ClipX;
	const float Pad = 16 * Ui;
	const float L = LineH(0.85f);
	float Y = Top;
	for (const FFeedLine& Line : Feed)
	{
		// 4 с видно, потом за секунду гаснет
		const float A = FMath::Clamp(5.f - (float)Line.Age, 0.f, 1.f);
		const float Bw = FMath::Min((float)Measure(Line.Message, 0.85f).X + 20 * Ui, W * 0.4f);
		FillBox(UiBox(W - Pad - Bw, Y, Bw, L + 8 * Ui), FLinearColor(PanelBg.R, PanelBg.G, PanelBg.B, PanelBg.A * A));
		FLinearColor C = Line.bGood ? ColOurs : ColTheirs;
		C.A = A;
		Text(Line.Message, W - Pad - Bw + 10 * Ui, Y + 4 * Ui, C, 0.85f, false, false, Bw - 20 * Ui);
		Y += L + 12 * Ui;
	}
}

void ARTHUD::DrawRadio(float Top)
{
	if (Radio.Num() == 0) return;
	const float W = Canvas->ClipX;
	const float Pad = 16 * Ui;
	// Слева под панелью машины: центр занят табло, баннером фазы и прицелом, справа — прилив, лента событий и кнопки
	const float ScoreW = FMath::Min(360 * Ui, W * 0.34f);
	const float Bw = FMath::Clamp(W / 2 - ScoreW / 2 - 2 * Pad, 200 * Ui, W * 0.4f);
	const float Inner = Bw - 26 * Ui;
	const float Scale = 1.1f;
	float Y = Top;
	for (const FRadioLine& Item : Radio)
	{
		// ~5 с видно, потом за секунду гаснет
		const float A = FMath::Clamp((float)(RTRadioTime - Item.Age), 0.f, 1.f);
		const float Bh = SpeakLine(Item.Line, 0, 0, Inner, Scale, A, false) + 14 * Ui;
		FillBox(UiBox(Pad, Y, Bw, Bh), FLinearColor(PanelBg.R, PanelBg.G, PanelBg.B, PanelBg.A * A));
		FLinearColor Edge = RTCampaign::SpeakerColor(Item.Line.Who);
		Edge.A *= A;
		FillBox(UiBox(Pad, Y, 4 * Ui, Bh), Edge);
		SpeakLine(Item.Line, Pad + 14 * Ui, Y + 7 * Ui, Inner, Scale, A, true);
		Y += Bh + 8 * Ui;
	}
}

void ARTHUD::DrawRespawn(ARTMatch* Match)
{
	if (Match->PlayerRespawnIn <= 0) return;
	const float W = Canvas->ClipX, H = Canvas->ClipY;
	const float L1 = LineH(2.f, true), L2 = LineH(1.1f);
	const float Bh = L1 + L2 + 40 * Ui;
	const float Y0 = H * 0.45f - Bh / 2;
	FillBox(UiBox(0, Y0, W, Bh), FLinearColor(0.05f, 0.005f, 0.f, 0.6f));
	Text(LOCTEXT("HudWrecked", "МАШИНА ПОДБИТА"), W / 2, Y0 + 14 * Ui, FLinearColor(0.9f, 0.2f, 0.08f), 2.f, true, true);
	Text(FText::Format(LOCTEXT("HudRespawnIn", "Снова в бою через {0} с — на своей базе"), FText::AsNumber(FMath::CeilToInt(Match->PlayerRespawnIn))),
		W / 2, Y0 + 20 * Ui + L1, Bone, 1.1f, true, false, W - 32 * Ui);
}

void ARTHUD::DrawMatch(ARTKrab* Tank, ARTTide* Tide, ARTMatch* Match)
{
	const float W = Canvas->ClipX, H = Canvas->ClipY;
	const float Pad = 16 * Ui;

	// Оптика и прицел (пока машина цела)
	if (Tank->bAlive)
	{
		if (Tank->View == ERTView::Scope)
		{
			DrawScope();
			Text(FText::FromString(FString::Printf(TEXT("×%.0f    %.0f м"), Tank->ScopeZoom(), Tank->AimDist)), W / 2, H / 2 + FMath::Min(H * 0.42f, W * 0.4f) * 0.55f, FLinearColor(0.55f, 0.8f, 0.42f), 1.f, true);
		}
		else
		{
			DrawLine(W / 2 - 9 * Ui, H / 2, W / 2 + 9 * Ui, H / 2, Bone, 2.f);
			DrawLine(W / 2, H / 2 - 9 * Ui, W / 2, H / 2 + 9 * Ui, Bone, 2.f);
			Text(FText::FromString(FString::Printf(TEXT("%.0f м"), Tank->AimDist)), W / 2 + 14 * Ui, H / 2 + 8 * Ui, Bone, 0.85f);
		}

		// Круг сведения: где упадёт снаряд и насколько широк разброс; дуга — перезарядка
		FVector2D Screen = FVector2D::ZeroVector;
		APlayerController* PC = GetOwningPlayerController();
		if (PC && PC->PlayerCameraManager && PC->ProjectWorldLocationToScreen(Tank->ImpactUE, Screen))
		{
			const FVector CamLoc = PC->PlayerCameraManager->GetCameraLocation();
			const float Fov = PC->PlayerCameraManager->GetFOVAngle();
			const double CamDist = FVector::Dist(CamLoc, Tank->ImpactUE) / RT::M;
			const double WorldR = FMath::Max(0.25, Tank->Spread * Tank->ImpactDist);
			const float Px = WorldR / (CamDist * FMath::Tan(FMath::DegreesToRadians(Fov) / 2)) * (W / 2);
			const float R = FMath::Clamp(Px, 13.f * Ui, H * 0.3f);
			const bool bBlocked = !Tank->CanShoot() || !Tank->bInRange;
			const double ReadyK = bBlocked ? 0 : 1 - Tank->Reload / Tank->ReloadTime();
			const FLinearColor Col = bBlocked ? Rust : Tank->Reload > 0 ? Hazard : Ready;
			Circle(Screen, R, FLinearColor(0.8f, 0.75f, 0.65f, 0.25f), 2.f);
			Circle(Screen, R, Col, 2.5f, 0.f, bBlocked ? 1.f : ReadyK);
		}
	}

	if (Match) DrawMarkers(Tank, Tide, Match);

	// Машина: имя, состояние, прочность, скорость, вода
	float LeftBottom = Pad;
	{
		const float Pw = FMath::Min(320 * Ui, W * 0.3f);
		const float L1 = LineH(1.1f, true), L2 = LineH(0.85f);
		const float HpH = 10 * Ui;
		const float Ph = 10 * Ui + L1 + 6 * Ui + HpH + 6 * Ui + 2 * L2 + 12 * Ui;
		Panel(Pad, Pad, Pw, Ph);
		LeftBottom = Pad + Ph;
		FText StateText = LOCTEXT("Land", "СУША");
		FLinearColor StateCol(0.4f, 0.55f, 0.25f);
		switch (Tank->State)
		{
		case ERTTankState::Wade: StateText = LOCTEXT("Wade", "ВБРОД"); StateCol = FLinearColor(0.2f, 0.6f, 0.7f); break;
		case ERTTankState::Float:
			StateText = Tank->CanShoot() ? LOCTEXT("Afloat", "НА ПЛАВУ") : LOCTEXT("Float", "НА ПЛАВУ · ПУШКА МОЛЧИТ");
			StateCol = Tank->CanShoot() ? FLinearColor(0.2f, 0.6f, 0.7f) : Rust;
			break;
		case ERTTankState::Stalled:
			StateText = FText::Format(LOCTEXT("StalledTow", "ЗАГЛОХ · БУКСИР ЧЕРЕЗ {0} с"), FText::AsNumber(FMath::Max(0, FMath::CeilToInt32(ARTMatch::TowDelay - Tank->StalledFor))));
			StateCol = Rust;
			break;
		case ERTTankState::Grounded: StateText = LOCTEXT("Grounded", "НА МЕЛИ"); StateCol = Hazard; break;
		default: break;
		}
		float Y = Pad + 10 * Ui;
		const FText Name = Tank->Spec().Name.ToUpper();
		Text(Name, Pad + 14 * Ui, Y, Bone, 1.1f, false, true);
		const float NameW = (float)Measure(Name, 1.1f, true).X;
		Text(StateText, Pad + 24 * Ui + NameW, Y + (L1 - L2) / 2, StateCol, 0.85f, false, false, Pw - NameW - 38 * Ui);
		Y += L1 + 6 * Ui;
		const double MaxHp = FMath::Max(1.0, Tank->MaxHp());
		const double HpK = Tank->Hp / MaxHp;
		Bar(Pad + 14 * Ui, Y, Pw - 28 * Ui, HpH, HpK, HpK > 0.5 ? Ready : HpK > 0.25 ? Hazard : Rust);
		Y += HpH + 6 * Ui;
		Text(FText::Format(LOCTEXT("HudHpSpeed", "Прочность {0}/{1} · {2} км/ч"), FText::AsNumber(FMath::CeilToInt(Tank->Hp)), FText::AsNumber(FMath::RoundToInt(MaxHp)),
			FText::AsNumber(FMath::RoundToInt(FMath::Abs(Tank->Speed) * 3.6))), Pad + 14 * Ui, Y, Mute, 0.85f, false, false, Pw - 28 * Ui);
		Y += L2;
		Text(FText::Format(LOCTEXT("HudWater", "Вода {0} · под машиной {1}"), Meters(Tide->Level(), true), Tank->Depth > 0.05 ? Meters(Tank->Depth, false) : LOCTEXT("Dry", "сухо")),
			Pad + 14 * Ui, Y, Mute, 0.85f, false, false, Pw - 28 * Ui);
	}

	// Прилив: фаза, время до следующей, полоса цикла (справа сверху)
	float RightBottom = Pad;
	{
		const float Pw = FMath::Min(300 * Ui, W * 0.27f);
		const float L1 = LineH(1.f, true), L2 = LineH(0.8f);
		const float SegH = 8 * Ui;
		const float Ph = 10 * Ui + L1 + 2 * Ui + L2 + 8 * Ui + SegH + 10 * Ui;
		const float Px = W - Pad - Pw, Py = Pad;
		Panel(Px, Py, Pw, Ph);
		Text(Tide->Phase().Name, Px + 14 * Ui, Py + 10 * Ui, Bone, 1.f, false, true);
		Text(FText::Format(LOCTEXT("Until", "{0} {1}"), Tide->NextPhase().Until, Clock(Tide->TimeLeft())), Px + 14 * Ui, Py + 12 * Ui + L1, Mute, 0.8f);
		const float By = Py + 20 * Ui + L1 + L2, Bw = Pw - 28 * Ui;
		float Bx = Px + 14 * Ui;
		const FLinearColor Segs[3] = { SegLow, SegHigh, SegStorm };
		for (int32 I = 0; I < Tide->Phases.Num(); ++I)
		{
			const float Sw = Bw * Tide->Phases[I].Duration / Tide->Total();
			Canvas->K2_DrawTexture(nullptr, FVector2D(Bx, By), FVector2D(Sw, SegH), FVector2D::ZeroVector, FVector2D::UnitVector, Segs[I % 3]);
			Bx += Sw;
		}
		const float Mx = Px + 14 * Ui + Bw * Tide->T / Tide->Total();
		Canvas->K2_DrawTexture(nullptr, FVector2D(Mx - 1.5f * Ui, By - 4 * Ui), FVector2D(3 * Ui, SegH + 8 * Ui), FVector2D::ZeroVector, FVector2D::UnitVector, Hazard);
		RightBottom = Py + Ph;
	}

	// Табло: таймер, счёт, маяки; лента событий под приливом
	if (Match) DrawScoreboard(Match);
	DrawFeed(RightBottom + 10 * Ui);
	// Рация кампании — под панелью машины
	DrawRadio(LeftBottom + 10 * Ui);

	// Баннер смены фазы, отметка попадания, сообщение
	if (BannerT > 0)
	{
		const FLinearColor A(1, 1, 1, FMath::Clamp((float)BannerT, 0.f, 1.f));
		Text(BannerTitle, W / 2, H * 0.3f, Hazard * A, 2.4f, true, true);
		Text(BannerText, W / 2, H * 0.3f + LineH(2.4f, true), Bone * A, 1.f, true, false, W - 2 * Pad);
	}
	if (HitT > 0) Text(HitMark, W / 2, H / 2 - 70 * Ui, Hazard, 1.3f, true, true);
	if (ToastT > 0)
	{
		const float Tw = FMath::Min((float)Measure(Toast, 0.9f).X + 40 * Ui, W * 0.6f);
		const float Th = LineH(0.9f) + 10 * Ui;
		const float Ty = H * 0.72f;
		Panel(W / 2 - Tw / 2, Ty, Tw, Th);
		Text(Toast, W / 2, Ty + 5 * Ui, Bone, 0.9f, true, false, Tw - 20 * Ui);
	}

	if (Match) DrawRespawn(Match);

	// Частота кадров в углу: её надо записывать для чекпоинтов курса
	Text(FText::Format(LOCTEXT("HudFps", "{0} к/с"), FText::AsNumber(FMath::RoundToInt(Fps))), 10 * Ui, Canvas->ClipY - LineH(0.75f) - 6 * Ui, Mute, 0.75f);

	if (Tank->bTouchMode) DrawTouch(Tank);
	else
	{
		const FText Keys = bDebug
			? LOCTEXT("HudKeysDebug", "W S газ · A D поворот · стрелки обзор · пробел огонь · Shift прицел · V из люка · T фаза")
			: LOCTEXT("HudKeys", "W S газ · A D поворот · стрелки обзор · пробел огонь · Shift прицел · V из люка");
		Text(Keys, W / 2, H - LineH(0.8f) - 10 * Ui, Mute, 0.8f, true, false, W - 2 * Pad);
	}
}

// ---------------------------------------------------------------- кадр

void ARTHUD::EnsureClientWorld()
{
	// Остров, эффекты и звук создаёт игровой режим, а он есть только на сервере.
	// Подключившийся телефон строит их сам: остров собирается из одного и того же «зерна», поэтому у всех одинаковый
	UWorld* World = GetWorld();
	if (!World || World->GetNetMode() != NM_Client || ARTIsland::Get(this)) return;
	FActorSpawnParameters P;
	P.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	World->SpawnActor<ARTEffects>(P);
	World->SpawnActor<ARTAudio>(P);
	TArray<FRTClearing> Clear;
	ARTMatch::Clearings(Clear);
	if (ARTIsland* Island = World->SpawnActor<ARTIsland>(P)) Island->Build(Clear);
}

void ARTHUD::DrawHUD()
{
	Super::DrawHUD();
	if (!Canvas) return;
	EnsureClientWorld();
	ARTKrab* Tank = Cast<ARTKrab>(GetOwningPawn());
	ARTTide* Tide = ARTTide::Get(this);
	ARTMatch* Match = ARTMatch::Get(this);
	if (!Tank || !Tide) return;
	Bind(Tank, Tide, Match);
	My = Tank->Team == 1 ? 1 : 0;
	// Выбор с верфи знает сервер: по нему он соберёт нашу машину в начале боя. В бою кампании машину задаёт бой
	const bool bCampFight = Match && Match->Mission >= 0 && Match->State != ERTMatchState::Shipyard;
	Tank->SetLoadout(bCampFight ? Match->PlayerType : Selected, GetSave()->ArmorLevel);

	// Один масштаб на весь интерфейс: на телефоне 6" текст крупный
	Ui = FMath::Clamp(Canvas->ClipY / 640.f, 1.f, 2.8f);

	const double Now = GetWorld()->GetRealTimeSeconds();
	const double Dt = LastTime > 0 ? FMath::Min(Now - LastTime, 0.1) : 0;
	if (Dt > 0) Fps = Fps > 0 ? FMath::Lerp(Fps, 1.0 / Dt, 0.08) : 1.0 / Dt;
	LastTime = Now;
	ToastT -= Dt;
	HitT -= Dt;
	BannerT -= Dt;
	NoticeT -= Dt;
	CampAge += Dt;
	for (FFeedLine& Line : Feed) Line.Age += Dt;
	for (FRadioLine& Item : Radio) Item.Age += Dt;
	Radio.RemoveAll([](const FRadioLine& Old) { return Old.Age > RTRadioTime; });

	// Сеть: удалось ли подключение, не пропала ли связь
	const ENetMode NetMode = GetNetMode();
	if (NetMode == NM_Client)
	{
		GNetJoinAddr.Reset();
		GNetWasClient = true;
	}
	else if (NetMode == NM_Standalone)
	{
		if (!GNetJoinAddr.IsEmpty() && FPlatformTime::Seconds() - GNetJoinStart > RTJoinTimeout)
		{
			GNetNotice = FText::Format(LOCTEXT("NetFailed", "Не удалось подключиться к {0}. Проверь адрес и что оба телефона в одной сети Wi-Fi."), FText::FromString(GNetJoinAddr));
			NoticeT = 10;
			GNetJoinAddr.Reset();
			if (GEngine) GEngine->CancelAllPending();
			bNetScreen = false;
		}
		else if (GNetWasClient && GNetJoinAddr.IsEmpty())
		{
			GNetWasClient = false;
			GNetNotice = LOCTEXT("NetLost", "Связь с хозяином игры пропала. Ты снова играешь один.");
			NoticeT = 10;
		}
	}
	Feed.RemoveAll([](const FFeedLine& Old) { return Old.Age > 5.0; });

	const ERTMatchState State = Match ? Match->State : ERTMatchState::Playing;
	if (State != DrawnState)
	{
		DrawnState = State;
		StateAge = 0;
		// Нажатия с прошлого экрана на новом не срабатывают
		if (ARTPlayerController* RTPC = ARTPlayerController::Of(GetOwningPlayerController())) RTPC->Flush();
	}
	else
	{
		StateAge += Dt;
	}
	ApplyInputMode(State);
	ReadMenuInput();

	switch (State)
	{
	case ERTMatchState::Shipyard:
		if (!Match) break;
		if (NetMode != NM_Standalone) CampScreen = ERTCampScreen::None; // кампания — только одному
		if (bNetScreen || (!GNetJoinAddr.IsEmpty() && NetMode == NM_Standalone)) DrawNet(Match);
		// Вступление при первом запуске (автосъёмка -RTShots его не показывает)
		else if (NetMode == NM_Standalone && !bNoSave && !GetSave()->bIntroSeen) DrawIntro();
		else if (CampScreen == ERTCampScreen::List) DrawCampList();
		else if (CampScreen == ERTCampScreen::Choice) DrawCampChoice();
		else if (CampScreen == ERTCampScreen::Briefing) DrawBriefing(Match);
		else DrawShipyard(Match);
		break;
	case ERTMatchState::Finished:
		if (!Match) break;
		if (ResultMission < 0) DrawResult(Match);
		else if (bShowEnding) DrawEnding(Match);
		else DrawCampResult(Match);
		break;
	default:
		DrawMatch(Tank, Tide, Match);
		break;
	}
}

// ---------------------------------------------------------------- игровой режим

ARTGameMode::ARTGameMode()
{
	DefaultPawnClass = ARTKrab::StaticClass();
	HUDClass = ARTHUD::StaticClass();
	PlayerControllerClass = ARTPlayerController::StaticClass();
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bTickEvenWhenPaused = true;
}

void ARTGameMode::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (bShots) ShotsTick();
}

void ARTGameMode::ShotsTick()
{
	ARTKrab* Tank = Cast<ARTKrab>(UGameplayStatics::GetPlayerPawn(this, 0));
	ARTTide* Tide = ARTTide::Get(this);
	ARTMatch* Match = ARTMatch::Get(this);
	if (!Tank || !Tide) return;

	// Верфь → бой (один StartMatch) → сцены боя → экран итога
	enum class EShotKind : uint8 { Shipyard, Play, Result };
	struct FShot
	{
		const TCHAR* Name;
		EShotKind Kind;
		int32 Phase;
		double X, Z, Heading, LookYaw, LookPitch;
		ERTView View;
		bool bFire;
	};
	static const FShot Shots[] = {
		{ TEXT("00_shipyard"), EShotKind::Shipyard, 0, 0, 0, 0, 0, 0, ERTView::Third, false },
		{ TEXT("01_third_low"), EShotKind::Play, 0, 0, 44, -90, -100, -8, ERTView::Third, false },
		{ TEXT("02_street"), EShotKind::Play, 0, -22, 8, -90, -95, -4, ERTView::Third, false },
		{ TEXT("03_fire"), EShotKind::Play, 0, -22, 8, -90, -90, -3, ERTView::Third, true },
		{ TEXT("04_scope"), EShotKind::Play, 0, -22, 8, -90, -90, -2, ERTView::Scope, false },
		{ TEXT("05_hatch"), EShotKind::Play, 0, -4, 30, -60, -40, -3, ERTView::First, false },
		{ TEXT("06_high_tide"), EShotKind::Play, 1, 8, 20, -150, -130, -12, ERTView::Third, false },
		{ TEXT("07_storm"), EShotKind::Play, 2, -40, 10, 20, 150, -10, ERTView::Third, false },
		{ TEXT("08_overview"), EShotKind::Play, 0, 30, 70, -110, -120, -25, ERTView::Third, false },
		{ TEXT("09_result"), EShotKind::Result, 0, 0, 0, 0, 0, 0, ERTView::Third, false },
	};
	const int32 Settle = 45; // кадров на сходимость Lumen и теней
	if (ShotStep >= UE_ARRAY_COUNT(Shots))
	{
		if (++ShotFrame > 10) FGenericPlatformMisc::RequestExit(false);
		return;
	}
	const FShot& S = Shots[ShotStep];
	if (ShotFrame == 0)
	{
		switch (S.Kind)
		{
		case EShotKind::Shipyard:
			break; // меню верфи поверх сцены, бой ещё не начат
		case EShotKind::Play:
			if (!Match) Tank->Start();
			else if (Match->State != ERTMatchState::Playing) Match->StartMatch(ERTVehicleType::Crab);
			Tide->T = Tide->PhaseStart(S.Phase) + 30;
			Tank->DebugPlace(S.X, S.Z, S.Heading, S.LookYaw, S.LookPitch, S.View);
			break;
		case EShotKind::Result:
			// Время боя почти вышло: на следующем кадре ARTMatch подведёт итог
			if (Match && Match->State == ERTMatchState::Playing) Match->TimeLeft = 0.01;
			break;
		}
	}
	if (S.bFire && ShotFrame == Settle - 4) Tank->Fire();
	if (ShotFrame == Settle)
	{
		const FString File = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("Shots") / FString(S.Name) + TEXT(".png"));
		FScreenshotRequest::RequestScreenshot(File, true, false);
		UE_LOG(LogTemp, Warning, TEXT("RT_SHOT %s"), *File);
	}
	if (++ShotFrame > Settle + 2)
	{
		ShotFrame = 0;
		ShotStep++;
	}
}

void ARTGameMode::InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage)
{
	Super::InitGame(MapName, Options, ErrorMessage);
	bShots = FParse::Param(FCommandLine::Get(), TEXT("RTShots"));
	if (GEngine) GEngine->bEnableOnScreenDebugMessages = false;
	UWorld* World = GetWorld();
	FActorSpawnParameters P;
	P.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;

	World->SpawnActor<ARTTide>(P);
	World->SpawnActor<ARTEffects>(P);
	// Бой «Прилив»: маяки, боты, счёт. До острова — он спрашивает у боя, где базы и маяки
	World->SpawnActor<ARTMatch>(P);
	World->SpawnActor<ARTAudio>(P);

	TArray<FRTClearing> Clear;
	ARTMatch::Clearings(Clear);
	ARTIsland* Island = World->SpawnActor<ARTIsland>(P);
	Island->Build(Clear);
}

APawn* ARTGameMode::SpawnDefaultPawnFor_Implementation(AController* NewPlayer, AActor* StartSpot)
{
	// Старт на южной улице, носом на север; ARTMatch потом ставит машину на базу
	const FTransform Start(FRotator(0, -90, 0), RT::ToUE(0, RT::GroundHeight(0, 44), 44));
	return SpawnDefaultPawnAtTransform(NewPlayer, Start);
}

#undef LOCTEXT_NAMESPACE
