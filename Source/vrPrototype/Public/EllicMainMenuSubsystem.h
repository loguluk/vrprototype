#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "EllicMainMenuSubsystem.generated.h"

class UEllicMainMenuWidget;

/**
 * Только на ПК (desktop/Windows): на карте меню (/Game/levels/menu) показывает меню с выбором режима
 * (старая арена / «Босс против зала») и кнопками server/client; старое menupc остаётся под фоном.
 * На Android/Pico desktop-меню не создаётся: UEllicHeadsetJoinSubsystem подключает по Y слева
 * (одно нажатие — одна попытка, good/bad перед глазами после результата).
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
