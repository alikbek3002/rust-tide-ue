#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "RTInput.generated.h"

/**
 * Контроллер игрока, который запоминает каждое нажатие как событие.
 * Опрос «нажато ли сейчас» раз в кадр терял быстрые касания и клики (палец успевал
 * коснуться и отпустить между кадрами) — из-за этого меню не реагировало.
 */
UCLASS()
class RUSTTIDE_API ARTPlayerController : public APlayerController
{
	GENERATED_BODY()

public:
	virtual bool InputTouch(const FTouchId TouchId, const ETouchType::Type Type, const FVector2D& TouchLocation, const float Force, const uint64 Timestamp) override;
	virtual bool InputKey(const FInputKeyEventArgs& Params) override;

	/** Точки, где палец (или мышь в эмуляторе) коснулся экрана, по порядку. Кто обработал — тот удаляет. */
	TArray<FVector2D> Taps;

	/** Клавиша сейчас зажата. */
	bool KeyDown(const FKey& Key) const { return Held.Contains(Key); }
	/** Клавишу нажали с прошлого вызова (каждое нажатие отдаётся один раз). */
	bool KeyPressed(const FKey& Key) { return Pressed.Remove(Key) > 0; }
	/** Забыть старые нажатия и касания (зовётся при смене экрана). */
	void Flush() { Taps.Reset(); Pressed.Reset(); }

	static ARTPlayerController* Of(const APlayerController* PC) { return const_cast<ARTPlayerController*>(Cast<ARTPlayerController>(PC)); }

private:
	TSet<FKey> Held;
	TSet<FKey> Pressed;
};
