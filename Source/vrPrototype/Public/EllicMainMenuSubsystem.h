#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "EllicMainMenuSubsystem.generated.h"

class UEllicMainMenuWidget;

/**
 * На карте меню (/Game/levels/menu) показывает новое главное меню с выбором режима
 * (старая арена / «Босс против зала») и старыми кнопками server/client.
 * Работает и на ПК (сервер), и в шлеме (клиент), поэтому F7/F8 на шлеме больше не нужны.
 * Само старое меню menupc остаётся под непрозрачным фоном нового виджета.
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
