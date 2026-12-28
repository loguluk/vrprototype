#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "EllicMainMenuSubsystem.generated.h"

class UEllicMainMenuWidget;

/**
 * Только на ПК (desktop/Windows): на карте меню (/Game/levels/menu) показывает меню с выбором режима
 * (старая арена / «Босс против зала») и кнопками server/client; старое menupc остаётся под фоном.
 * На Android/Pico подсистема не создаётся: там, как в версии 1f564df, работает старое 3D-меню VRPawn
 * (/Game/VRTemplate/Blueprints/Menu + WidgetMenu): B на правом контроллере открывает меню,
 * левый курок нажимает client и подключает шлем к серверу ПК (в ту карту, которую запустил ПК).
 */
UCLASS()
class VRPROTOTYPE_API UEllicMainMenuSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;

private:
	UPROPERTY()
	TObjectPtr<UEllicMainMenuWidget> MenuWidget;
};
