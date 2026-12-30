#pragma once

#include "CoreMinimal.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "Tickable.h"
#include "Interfaces/OnlineSessionInterface.h"
#include "EllicJoinRetry.h"
#include "EllicLanDiscovery.h"
#include "EllicHeadsetJoinSubsystem.generated.h"

class APlayerController;
class UTextRenderComponent;

/** One left-Y press retries LAN joining until connected; reports good/bad in VR. */
UCLASS()
class VRPROTOTYPE_API UEllicHeadsetJoinSubsystem : public UGameInstanceSubsystem, public FTickableGameObject
{
	GENERATED_BODY()

public:
	virtual bool ShouldCreateSubsystem(UObject* Outer) const override;
	virtual void Initialize(FSubsystemCollectionBase& Collection) override;
	virtual void Deinitialize() override;
	virtual void Tick(float DeltaTime) override;
	virtual bool IsTickable() const override { return !IsTemplate(); }
	virtual TStatId GetStatId() const override { RETURN_QUICK_DECLARE_CYCLE_STAT(UEllicHeadsetJoinSubsystem, STATGROUP_Tickables); }
	virtual UWorld* GetTickableGameObjectWorld() const override { return GetWorld(); }
	void CancelJoining();

private:
	enum class EJoinState : uint8 { Idle, Returning, Destroying, Discovering, Finding, Joining, Traveling, Connected };
	void BeginAttempt();
	void BeginDiscovery();
	void TravelToServer(const FString& Address);
	void FindServer();
	void OnFindComplete(bool bSuccess);
	void OnJoinComplete(FName Name, EOnJoinSessionCompleteResult::Type Result);
	void ClearSessionDelegates();
	void Fail(const FString& Reason);
	void ShowStatus(const FString& Text, bool bSuccess);
	void UpdateStatusText(APlayerController* PC);
	void DisableLegacyJoinUI(APlayerController* PC);

	EJoinState JoinState = EJoinState::Idle;
	FEllicJoinRetry JoinRetry;
	bool bPreviousY = false;
	double AttemptStarted = 0.0;
	double StatusUntil = 0.0;
	float LegacyUITimer = 0.0f;
	FString StatusText;
	FColor StatusColor = FColor::White;
	TSharedPtr<FOnlineSessionSearch> SessionSearch;
	FDelegateHandle FindHandle, JoinHandle, DestroyHandle, NetworkFailureHandle, TravelFailureHandle;
	TWeakObjectPtr<UTextRenderComponent> StatusComponent;
	FEllicLanDiscovery Discovery;
	FString HeadsetId;
	FString LastConnectAddress;
	FString CachedAddress;
	FString ArenaCandidate;
	double DiscoveryStarted = 0.0;
	double LastProbe = -1000.0;
	double LastRecoveryPress = -1000.0;
	int32 AttemptCount = 0;
	bool bExplicitLeave = false;
};
