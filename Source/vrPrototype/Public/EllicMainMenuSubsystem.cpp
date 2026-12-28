#include "EllicMainMenuSubsystem.h"

#include "Blueprint/UserWidget.h"
#include "Engine/World.h"
#include "EllicMainMenuWidget.h"
#include "GameFramework/PlayerController.h"

bool UEllicMainMenuSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
#if PLATFORM_ANDROID
	// На шлеме/Android остаётся старое 3D-меню VRPawn: /Game/VRTemplate/Blueprints/Menu + WidgetMenu
	// (кнопка B на правом контроллере открывает меню, левый курок нажимает client) — как в 1f564df.
	// C++-меню с выбором режима нужно только на ПК-сервере; на шлеме его не показываем и не меняем InputMode.
	return false;
#else
	UWorld* World = Cast<UWorld>(Outer);
	if (!World || !World->IsGameWorld())
	{
		return false;
	}
	return World->GetMapName().Contains(TEXT("menu"));
#endif
}

void UEllicMainMenuSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	if (MenuWidget)
	{
		return;
	}
	MenuWidget = CreateWidget<UEllicMainMenuWidget>(&InWorld, UEllicMainMenuWidget::StaticClass());
	if (MenuWidget)
	{
		// ZOrder 1000 — поверх старого menupc (ZOrder 0), который создаёт LevelScript карты menu.
		MenuWidget->AddToViewport(1000);
	}
	if (APlayerController* PC = InWorld.GetFirstPlayerController())
	{
		PC->bShowMouseCursor = true;
		FInputModeGameAndUI Mode;
		Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		Mode.SetHideCursorDuringCapture(false);
		PC->SetInputMode(Mode);
	}
}

void UEllicMainMenuSubsystem::Deinitialize()
{
	if (MenuWidget)
	{
		MenuWidget->RemoveFromParent();
		MenuWidget = nullptr;
	}
	Super::Deinitialize();
}
