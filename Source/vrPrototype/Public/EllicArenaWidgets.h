#pragma once

#include "CoreMinimal.h"
#include "Math/Box2D.h"
#include "EllicArenaTypes.h"
#include "Blueprint/UserWidget.h"
#include "EllicArenaWidgets.generated.h"

class AEllicArenaGameState;
class AEllicArenaPlayerController;
class UTextBlock;
class UButton;
class UWidget;

/** Small head-locked HUD: time, ammo, own score, opponent score and a short +2/+1 popup. */
UCLASS()
class VRPROTOTYPE_API UEllicArenaHudWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	void Refresh(AEllicArenaPlayerController* PC, AEllicArenaGameState* GS, float DeltaSeconds);

protected:
	virtual void NativeOnInitialized() override;

private:
	UPROPERTY()
	TObjectPtr<UTextBlock> HudText;

	UPROPERTY()
	TObjectPtr<UTextBlock> PopupText;

	int32 LastPopupSerial = -1;
	float PopupTimeLeft = 0.0f;
};

/** Floating context menu: waiting message, side selection (Sharks / Robots), final result and "Заново". */
UCLASS()
class VRPROTOTYPE_API UEllicArenaMenuWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	void Refresh(AEllicArenaPlayerController* PC, AEllicArenaGameState* GS);
	bool GetSideButtonRect(EEllicSide Side, FBox2D& OutRect) const;
	bool GetRestartButtonRect(FBox2D& OutRect) const;
	bool GetMainMenuButtonRect(FBox2D& OutRect) const;

protected:
	virtual void NativeOnInitialized() override;

private:
	UFUNCTION()
	void OnSharksClicked();

	UFUNCTION()
	void OnRobotsClicked();

	UFUNCTION()
	void OnRestartClicked();
	UFUNCTION() void OnMainMenuClicked();

	UPROPERTY()
	TObjectPtr<UTextBlock> TitleText;

	UPROPERTY()
	TObjectPtr<UTextBlock> InfoText;

	UPROPERTY()
	TObjectPtr<UTextBlock> HintText;

	UPROPERTY()
	TObjectPtr<UWidget> ButtonsRow;

	UPROPERTY()
	TObjectPtr<UButton> SharksButton;

	UPROPERTY()
	TObjectPtr<UButton> RobotsButton;

	UPROPERTY()
	TObjectPtr<UTextBlock> SharksLabel;

	UPROPERTY()
	TObjectPtr<UTextBlock> RobotsLabel;

	UPROPERTY()
	TObjectPtr<UWidget> RestartBox;

	UPROPERTY()
	TObjectPtr<UButton> RestartButton;
	UPROPERTY() TObjectPtr<UWidget> MainMenuBox;
	UPROPERTY() TObjectPtr<UButton> MainMenuButton;

	TWeakObjectPtr<AEllicArenaPlayerController> OwnerPC;
};

/** World-space New Year sign: bright Cyrillic text on a translucent dark plate. */
UCLASS()
class VRPROTOTYPE_API UEllicSignWidget : public UUserWidget
{
	GENERATED_BODY()

protected:
	virtual void NativeOnInitialized() override;
};

/** 2D full-screen status panel for the PC server (never a dark screen). */
UCLASS()
class VRPROTOTYPE_API UEllicServerStatusWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	void Refresh(AEllicArenaGameState* GS, float DeltaSeconds);
	void SetController(AEllicArenaPlayerController* InPC);

protected:
	virtual void NativeOnInitialized() override;

private:
	UFUNCTION()
	void OnStartClicked();

	UFUNCTION()
	void OnStopClicked();
	UFUNCTION() void OnMainMenuClicked();
	UFUNCTION() void OnHallClicked();

	UPROPERTY()
	TObjectPtr<UTextBlock> PhaseText;

	UPROPERTY()
	TObjectPtr<UTextBlock> PlayersText;

	UPROPERTY()
	TObjectPtr<UTextBlock> ScoreText;

	UPROPERTY()
	TObjectPtr<UTextBlock> ConnectionText;

	UPROPERTY()
	TObjectPtr<UButton> StartButton;

	UPROPERTY()
	TObjectPtr<UButton> StopButton;
	UPROPERTY() TObjectPtr<UButton> MainMenuButton;
	UPROPERTY() TObjectPtr<UButton> HallButton;

	UPROPERTY()
	TObjectPtr<UTextBlock> ControlHintText;

	TWeakObjectPtr<AEllicArenaPlayerController> OwnerPC;
};
