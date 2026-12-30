#pragma once

#include "CoreMinimal.h"
#include "GameFramework/PlayerController.h"
#include "Math/Box2D.h"
#include "EllicArenaTypes.h"
#include "EllicArenaPlayerController.generated.h"

class UWidgetComponent;
class UWidgetInteractionComponent;
class UStaticMeshComponent;
class UEllicArenaHudWidget;
class UEllicArenaMenuWidget;
class UEllicServerStatusWidget;
class UEllicBossCabinWidget;
class AEllicBossVisuals;
class AEllicArenaGameState;
class AEllicArenaPlayerController;

UCLASS()
class VRPROTOTYPE_API AEllicArenaPlayerController : public APlayerController
{
	GENERATED_BODY()

public:
	AEllicArenaPlayerController();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "ELLIC|Arena")
	int32 ArenaSlot = -1;
	UPROPERTY(Replicated, BlueprintReadOnly, Category = "ELLIC|Arena")
	bool bHeadsetReady = false;
	FString HeadsetDeviceId; // Server-side login option; not a network address.

	void SetArenaSlot(int32 InSlot) { ArenaSlot = InSlot; }
	int32 GetArenaSlot() const { return ArenaSlot; }

	void RequestSelectSide(EEllicSide Side);
	void RequestRestartMatch();
	void RequestMainMenu();
	void RequestOpenBossHall();
	FString GetBossRoundPhase() const;
	void RequestSetArenaCenter(const FVector& Center);
	void RequestSetArenaCenterFromLeftHand(const FVector& FallbackCenter, bool bFallbackValid, const FVector& AimDirection);

	/** PC server UI controls (host controller only). */
	void RequestServerStartMatch();
	void RequestServerStopMatch();

	UFUNCTION(Server, Reliable, WithValidation)
	void ServerSelectSide(EEllicSide Side);

	UFUNCTION(Server, Reliable, WithValidation)
	void ServerRestartMatch();

	UFUNCTION(Server, Reliable, WithValidation)
	void ServerSetArenaCenter(FVector Center);

	UFUNCTION(Server, Reliable, WithValidation)
	void ServerSetArenaCenterFromHand(FVector FallbackCenter, bool bFallbackValid, FVector AimDirection);

	UFUNCTION(Server, Unreliable)
	void ServerUpdateLeftPose(FVector HandLocation, FRotator HandRotation, FVector AimLocation, FVector AimDirection, FVector HeadLocation, FRotator HeadRotation);

	/** Режим «Босс»: клиент сообщает серверу, зажат ли курок (для непрерывного огня босса в HTML). */
	UFUNCTION(Server, Unreliable)
	void ServerSetBossFireHeld(bool bHeld);
	bool IsBossFireHeld() const { return bServerBossFireHeld; }

	UFUNCTION(Server, Reliable, WithValidation)
	void ServerEllicFire(FVector Origin, FVector Direction);


	bool GetServerLeftPose(FVector& OutHandLocation, FVector& OutAimDirection) const;
	bool GetServerHeadPose(FVector& OutHeadLocation, FRotator& OutHeadRotation) const;

	/** Makes the VRPawn's big robot avatar and hand representations visible on every view. */
	static void ConfigureVRPawnAvatar(APawn* Pawn, bool bLocalOwner);
	static void ApplyVRPawnAvatarPose(APawn* Pawn, bool bLocalOwner, const FTransform& LeftHandTransform, const FTransform& RobotTransform, bool bHasPose);
	static FTransform MakeRobotTransform(const FVector& HeadLocation, const FRotator& HeadRotation);

	UFUNCTION(Client, Reliable)
	void ClientTeleportPawn(FVector Location, FRotator Rotation);
	UFUNCTION(Client, Reliable)
	void ClientPlaceBossPawn(FVector FloorLocation);
	UFUNCTION(Server, Reliable)
	void ServerBossPlaced(FVector PawnLocation, FVector HeadLocation);
	UFUNCTION(Server, Reliable)
	void ServerRecoverHeadset();

	UFUNCTION(Server, Reliable, WithValidation)
	void ServerEllicTestFire();

	UFUNCTION(Exec) void EllicSelectSharks();
	UFUNCTION(Exec) void EllicSelectRobots();
	UFUNCTION(Exec) void EllicRestart();
	UFUNCTION(Exec) void EllicSetCenter(float X, float Y);
	UFUNCTION(Exec) void EllicTestFire();
	UFUNCTION(Exec) void EllicCallShoot();
	UFUNCTION(Exec) void EllicSetAmmo(int32 NewAmmo);
	UFUNCTION(Exec) void EllicLogState();

	bool IsServerHostController() const;

	/** Режим «Босс против зала»: локальный игрок на копии круглой карты — это старый VR-игрок (пилот ELLIC), а не серверный наблюдатель. */
	void SetBossPilotLocal(bool bEnable) { bBossPilotLocal = bEnable; }
	bool IsBossPilotLocal() const { return bBossPilotLocal; }
	/** Уменьшение старого робота-аватара ELLIC в Boss-режиме (1.0 = старые 1.4 м). */
	static void SetBossRobotScale(float InScale);

private:
	bool bBossPilotLocal = false;
	void EnsureLocalUi();
	void DisableOldVrUi(APawn* InPawn);
	void UpdateLocalClientInput(APawn* InPawn, AEllicArenaGameState* GS, float DeltaSeconds);
	void UpdatePassthrough(float DeltaSeconds);
	void HandleAppEnteredForeground();
	void UpdateHostStatus(AEllicArenaGameState* GS, float DeltaSeconds);
	void UpdateLocalCabin(APawn* Pawn);
	void UpdateBossCabinHud(APawn* InPawn, AEllicArenaGameState* GS, float DeltaSeconds);
	void UpdateLocalLaser(const FVector& AimStart, const FVector& AimDir, bool bPlaying);
	void UpdateRay(UStaticMeshComponent* Ray, const FVector& Start, const FVector& End, float Thickness);
	USceneComponent* FindPawnComponent(APawn* InPawn, const TCHAR* NamePart) const;
	USceneComponent* FindPawnComponentExact(APawn* InPawn, const TCHAR* ExactName) const;
	USceneComponent* FindClientLeftAimSource(APawn* InPawn) const;
	USceneComponent* FindClientLeftHandPositionSource(APawn* InPawn) const;
	USceneComponent* FindClientGunSource(APawn* InPawn) const;
	bool IsAnyTriggerDown(const TArray<FKey>& Keys) const;
	bool IsLeftTriggerDown() const;
	int32 ReadLocalAmmo(const APawn* InPawn) const;
	void SetLocalAmmo(APawn* InPawn, int32 NewAmmo) const;

	UPROPERTY()
	TObjectPtr<UWidgetComponent> HudWidgetComp;

	UPROPERTY()
	TObjectPtr<UWidgetComponent> MenuWidgetComp;

	UPROPERTY()
	TObjectPtr<UEllicArenaHudWidget> HudWidget;

	UPROPERTY()
	TObjectPtr<UEllicArenaMenuWidget> MenuWidget;

	UPROPERTY()
	TObjectPtr<UWidgetInteractionComponent> InteractionComp;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> LeftRayMesh;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> LaserSightMesh;

	UPROPERTY()
	TObjectPtr<class UMaterialInstanceDynamic> LaserSightMat;

	// Local 3D mech cabin around this player. Attached to the right controller and positioned
	// at headset/eye level captured at creation; head rotation never moves it.
	UPROPERTY()
	TObjectPtr<USceneComponent> CabinRoot;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> CabinParts;

	UPROPERTY()
	TObjectPtr<class UMaterialInstanceDynamic> CabinMatFrame;

	UPROPERTY()
	TObjectPtr<class UMaterialInstanceDynamic> CabinMatPanel;

	UPROPERTY()
	TObjectPtr<class UMaterialInstanceDynamic> CabinMatCyan;

	UPROPERTY()
	TObjectPtr<class UMaterialInstanceDynamic> CabinMatGreen;

	UPROPERTY()
	TObjectPtr<class UMaterialInstanceDynamic> CabinMatAmber;

	bool bCabinCreated = false;

	UPROPERTY()
	TObjectPtr<UWidgetComponent> BossCabinHudComp;

	UPROPERTY()
	TObjectPtr<UEllicBossCabinWidget> BossCabinHud;

	TWeakObjectPtr<AEllicBossVisuals> CachedBossVisuals;
	float BossHudTimer = 0.0f;

	UPROPERTY()
	TObjectPtr<UWidgetComponent> OldVrWidgetComp;

	UPROPERTY()
	TObjectPtr<UEllicServerStatusWidget> ServerStatusWidget;

	FBox2D MenuSharksRect;
	FBox2D MenuRobotsRect;
	FBox2D MenuRestartRect;
	bool bMenuRectsValid = false;
	bool bPanelRayHit = false;
	FVector PanelRayHitPoint = FVector::ZeroVector;
	EEllicSide HoveredMenuSide = EEllicSide::None;
	bool bHoveredRestart = false;

	// Server-side copy of the latest left-hand pose sent by this client.
	FVector ServerLeftHandLocation = FVector::ZeroVector;
	FRotator ServerLeftHandRotation = FRotator::ZeroRotator;
	FVector ServerLeftAimDirection = FVector::ForwardVector;
	FVector ServerHeadLocation = FVector::ZeroVector;
	FRotator ServerHeadRotation = FRotator::ZeroRotator;
	bool bHasServerLeftPose = false;
	bool bHasServerHeadPose = false;
	double LastServerHeadPoseAt = -1000.0;
	bool bServerBossFireHeld = false;
	float PoseSyncTimer = 0.0f;
	float BossFireSyncTimer = 0.0f;
	bool bLastBossFireSent = false;
	float AvatarConfigTimer = 0.0f;

	UPROPERTY()
	TObjectPtr<class UMaterialInstanceDynamic> RayMatGood;

	UPROPERTY()
	TObjectPtr<class UMaterialInstanceDynamic> RayMatBad;

	bool bLocalUiInitialized = false;
	bool bOldUiDisabled = false;
	bool bLoggedHostStatus = false;
	bool bPawnInputInitialized = false;
	bool bPawnInputEnabled = false;
	bool bMenuVisibleLast = false;
	bool bInteractionActive = false;
	bool bPrevLeftTrigger = false;
	bool bLoggedLeftTriggerState = false;
	bool bUiPointerDown = false;
	bool bCalibrating = false;
	bool bCalibValid = false;
	bool bPreviewShown = false;
	FVector CalibPoint = FVector::ZeroVector;
	bool bPassthroughRequested = false;
	bool bLoggedPassthroughFailure = false;
	float PassthroughCheckTimer = 0.0f;
	FDelegateHandle ForegroundDelegateHandle;
	bool bHasPendingTeleport = false;
	FVector PendingTeleportLocation = FVector::ZeroVector;
	FRotator PendingTeleportRotation = FRotator::ZeroRotator;
	bool bPendingBossPlacement = false;
	float BossPlacementDelay = 0.0f;
	FVector BossPlacementFloor = FVector::ZeroVector;

	// Movement-based ammo: every ~3 m travelled on the arena adds +1 round (max 10).
	// Standing still grants nothing. The legacy VRPawn AMMO variable is used for actual shooting/HUD.
	bool bWasPlayingForAmmo = false;
	bool bMoveAmmoInit = false;
	FVector MoveAmmoLastPoint = FVector::ZeroVector;
	float MoveAmmoAccum = 0.0f;

	// Optional command-line test driver (inactive unless -EllicAutoSide=Sharks|Robots is passed).
	FString AutoSide;
	bool bAutoFireTest = false;
	float AutoFireElapsed = 0.0f;
	bool bFakeCabinTest = false;
	float FakeCabinPitch = 0.0f;
	bool bAutoRealShoot = false;
	bool bAutoWalkTest = false;
	bool bAutoWalkInit = false;
	FVector AutoWalkBase = FVector::ZeroVector;
	float AutoWalkPhase = 0.0f;
	float AutoWalkLogTimer = 0.0f;
	bool bAutoAmmoInit = false;
	bool bAutoCenterSet = false;
	bool bAutoCenterSent = false;
	float AutoCenterX = 0.0f;
	float AutoCenterY = 0.0f;
	bool bAutoSelected = false;
	bool bAutoRestartSent = false;
	float AutoThinkTimer = 0.0f;
	float AutoFinishedTime = 0.0f;
};
