#pragma once

#include "CoreMinimal.h"
#include "Subsystems/WorldSubsystem.h"
#include "Widgets/SWidget.h"
#include "EllicModeSwitchSubsystem.generated.h"

struct FInputKeyEventArgs;

/**
 * Переключение двух режимов на ПК-хосте (старая арена /Game/tester и «Босс против зала» /Game/levels/BossArena).
 * Небольшая панель в левом нижнем углу + горячие клавиши F7 (старая арена) и F8 (Босс против зала).
 * (F1–F5 в UE заняты отладочными viewmode-командами, поэтому взяты свободные F7/F8.)
 * Показывается только на локальном ПК-хосте (не на сетевых клиентах и не на Android/Pico).
 */
UCLASS()
class VRPROTOTYPE_API UEllicModeSwitchSubsystem : public UWorldSubsystem
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void OnWorldBeginPlay(UWorld& InWorld) override;
	virtual void Deinitialize() override;

private:
	void BuildOverlay();
	void HandleViewportKey(const FInputKeyEventArgs& Args);
	void OpenArena(bool bBossMode);
	bool IsBossMap() const;

	TWeakObjectPtr<UWorld> GameWorld;
	TSharedPtr<SWidget> OverlayWidget;
	FDelegateHandle ViewportKeyHandle;
};
