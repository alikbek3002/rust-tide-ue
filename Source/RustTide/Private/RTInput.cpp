#include "RTInput.h"
#include "InputKeyEventArgs.h"

bool ARTPlayerController::InputTouch(const FTouchId TouchId, const ETouchType::Type Type, const FVector2D& TouchLocation, const float Force, const uint64 Timestamp)
{
	if (Type == ETouchType::Began)
	{
		Taps.Add(TouchLocation);
		if (Taps.Num() > 8) Taps.RemoveAt(0);
	}
	return Super::InputTouch(TouchId, Type, TouchLocation, Force, Timestamp);
}

bool ARTPlayerController::InputKey(const FInputKeyEventArgs& Params)
{
	if (Params.Event == IE_Pressed)
	{
		Held.Add(Params.Key);
		Pressed.Add(Params.Key);
	}
	else if (Params.Event == IE_Released)
	{
		Held.Remove(Params.Key);
	}
	return Super::InputKey(Params);
}
