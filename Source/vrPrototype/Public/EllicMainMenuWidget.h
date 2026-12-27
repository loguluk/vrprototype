#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "Interfaces/OnlineSessionInterface.h"
#include "OnlineSessionSettings.h"
#include "EllicMainMenuWidget.generated.h"

class UButton;
class UTextBlock;
class UBorder;

/**
 * Главное меню входа (как старое menupc, но с выбором режима):
 *  - режим: «Старая арена» (/Game/tester) или «Босс против зала» (/Game/levels/BossArena);
 *  - server — ПК создаёт LAN-сессию и поднимает listen-сервер выбранной карты;
 *  - client — шлем ищет сессию ПК и подключается к ней (карта определяется сервером).
 * Кнопки стандартные UMG, видны и на ПК, и в шлеме, как старое меню.
 * Сессии OnlineSubsystem используются напрямую (те же настройки, что в старой меню-меню/EnsureLanSession).
 */
UCLASS()
class VRPROTOTYPE_API UEllicMainMenuWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	UEllicMainMenuWidget(const FObjectInitializer& ObjectInitializer);

protected:
	virtual void NativeOnInitialized() override;
	virtual void NativeConstruct() override;

private:
	UFUNCTION() void OnOldModeClicked();
	UFUNCTION() void OnBossModeClicked();
	UFUNCTION() void OnServerClicked();
	UFUNCTION() void OnClientClicked();

	void OnCreateSessionComplete(FName SessionName, bool bWasSuccessful);
	void OnStartSessionComplete(FName SessionName, bool bWasSuccessful);
	void OnFindSessionsComplete(bool bWasSuccessful);
	void OnJoinSessionComplete(FName SessionName, EOnJoinSessionCompleteResult::Type Result);

	void CreateServerSession();
	void FindServerSession();
	void StartClientTravel(const FString& ConnectString);
	void ShowModeMap();
	void UpdateModeUI();
	void SetStatus(const FString& Text, bool bError = false);
	void SetBusy(bool bInBusy);

	UButton* MakeButton(const FString& Label, int32 FontSize);

	UPROPERTY() TObjectPtr<UButton> OldModeButton;
	UPROPERTY() TObjectPtr<UButton> BossModeButton;
	UPROPERTY() TObjectPtr<UButton> ServerButton;
	UPROPERTY() TObjectPtr<UButton> ClientButton;
	UPROPERTY() TObjectPtr<UTextBlock> ModeInfoText;
	UPROPERTY() TObjectPtr<UTextBlock> StatusText;

	TSharedPtr<FOnlineSessionSearch> SessionSearch;
	FDelegateHandle CreateDelegateHandle;
	FDelegateHandle StartDelegateHandle;
	FDelegateHandle FindDelegateHandle;
	FDelegateHandle JoinDelegateHandle;

	bool bBossSelected = false;
	bool bBusy = false;
	bool bBossPending = false;
};
