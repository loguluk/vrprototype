#include "EllicModeSwitchSubsystem.h"

#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Engine/World.h"
#include "InputKeyEventArgs.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Widgets/Input/SButton.h"
#include "Widgets/Layout/SBorder.h"
#include "Widgets/Layout/SBox.h"
#include "Widgets/SBoxPanel.h"
#include "Widgets/Text/STextBlock.h"

bool UEllicModeSwitchSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
#if PLATFORM_ANDROID
	return false; // шлем/телефон — только клиент; переключение режимов на ПК-хосте
#else
	UWorld* World = Cast<UWorld>(Outer);
	if (!World || !World->IsGameWorld())
	{
		return false;
	}
	if (World->GetNetMode() == NM_Client)
	{
		return false;
	}
	return true;
#endif
}

void UEllicModeSwitchSubsystem::OnWorldBeginPlay(UWorld& InWorld)
{
	Super::OnWorldBeginPlay(InWorld);
	GameWorld = &InWorld;
	if (FParse::Param(FCommandLine::Get(), TEXT("NoModeSwitch")))
	{
		return;
	}
	if (!GEngine || !GEngine->GameViewport)
	{
		return;
	}
	BuildOverlay();
	// OnInputKey работает и в редакторе, и в собранной игре (в отличие от WITH_EDITOR-only Slate listener).
	ViewportKeyHandle = GEngine->GameViewport->OnInputKey().AddUObject(this, &UEllicModeSwitchSubsystem::HandleViewportKey);
}

void UEllicModeSwitchSubsystem::Deinitialize()
{
	if (ViewportKeyHandle.IsValid() && GEngine && GEngine->GameViewport)
	{
		GEngine->GameViewport->OnInputKey().Remove(ViewportKeyHandle);
	}
	ViewportKeyHandle.Reset();
	if (OverlayWidget.IsValid() && GEngine && GEngine->GameViewport)
	{
		GEngine->GameViewport->RemoveViewportWidgetContent(OverlayWidget.ToSharedRef());
	}
	OverlayWidget.Reset();
	GameWorld.Reset();
	Super::Deinitialize();
}

bool UEllicModeSwitchSubsystem::IsBossMap() const
{
	if (const UWorld* World = GameWorld.Get())
	{
		return World->GetMapName().Contains(TEXT("BossArena"));
	}
	return false;
}

void UEllicModeSwitchSubsystem::BuildOverlay()
{
	const bool bBoss = IsBossMap();
	OverlayWidget = SNew(SBox)
		.HAlign(HAlign_Left)
		.VAlign(VAlign_Bottom)
		.Padding(FMargin(12.0f, 12.0f, 12.0f, 12.0f))
		[
			SNew(SBorder)
			.BorderBackgroundColor(FLinearColor(0.02f, 0.05f, 0.10f, 0.82f))
			.Padding(FMargin(10.0f, 8.0f))
			[
				SNew(SVerticalBox)
				+ SVerticalBox::Slot()
				.AutoHeight()
				[
					SNew(STextBlock)
					.Text(FText::FromString(FString::Printf(TEXT("Режим (ПК-сервер Unreal): %s"), bBoss ? TEXT("Босс против зала") : TEXT("Старая арена"))))
					.ColorAndOpacity(FSlateColor(FLinearColor(0.65f, 0.82f, 1.0f, 1.0f)))
				]
				+ SVerticalBox::Slot()
				.AutoHeight()
				.Padding(0.0f, 6.0f, 0.0f, 0.0f)
				[
					SNew(SHorizontalBox)
					+ SHorizontalBox::Slot()
					.AutoWidth()
					.Padding(0.0f, 0.0f, 6.0f, 0.0f)
					[
						SNew(SButton)
						.OnClicked_Lambda([this]()
						{
							OpenArena(false);
							return FReply::Handled();
						})
						[
							SNew(STextBlock).Text(FText::FromString(TEXT("Старая арена (F7)")))
						]
					]
					+ SHorizontalBox::Slot()
					.AutoWidth()
					[
						SNew(SButton)
						.OnClicked_Lambda([this]()
						{
							OpenArena(true);
							return FReply::Handled();
						})
						[
							SNew(STextBlock).Text(FText::FromString(TEXT("Босс против зала (F8)")))
						]
					]
				]
			]
		];
	GEngine->GameViewport->AddViewportWidgetContent(OverlayWidget.ToSharedRef(), 100);
}

void UEllicModeSwitchSubsystem::HandleViewportKey(const FInputKeyEventArgs& Args)
{
	if (Args.Event != IE_Pressed)
	{
		return;
	}
	if (Args.Key == EKeys::F7)
	{
		OpenArena(false);
	}
	else if (Args.Key == EKeys::F8)
	{
		OpenArena(true);
	}
}

void UEllicModeSwitchSubsystem::OpenArena(bool bBossMode)
{
	UWorld* World = GameWorld.Get();
	if (!World)
	{
		return;
	}
	if (bBossMode == IsBossMap())
	{
		return; // уже в этом режиме
	}
	const FName MapName = bBossMode ? FName(TEXT("/Game/levels/BossArena")) : FName(TEXT("/Game/tester"));
	UGameplayStatics::OpenLevel(World, MapName);
}
