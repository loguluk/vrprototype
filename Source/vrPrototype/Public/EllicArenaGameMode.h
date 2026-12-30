#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameModeBase.h"
#include "EllicArenaTypes.h"
#include "EllicLanDiscovery.h"
#include "EllicArenaGameMode.generated.h"

class AEllicArenaGameState;
class AEllicArenaPlayerController;
class AEllicWanderer;
class AEllicGift;

UCLASS()
class VRPROTOTYPE_API AEllicArenaGameMode : public AGameModeBase
{
	GENERATED_BODY()

public:
	AEllicArenaGameMode();

	virtual void InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage) override;
	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void PostLogin(APlayerController* NewPlayer) override;
	virtual void Logout(AController* Exiting) override;
	virtual void HandleStartingNewPlayer_Implementation(APlayerController* NewPlayer) override;
	virtual UClass* GetDefaultPawnClassForController_Implementation(AController* InController) override;

	void HandleSelectSide(APlayerController* PC, EEllicSide Side);
	void HandleRestartMatch(APlayerController* PC);
	void HandleSetArenaCenter(APlayerController* PC, const FVector& Center);
	void HandleSetArenaCenterFromHand(APlayerController* PC, const FVector& FallbackCenter, bool bFallbackValid, const FVector& AimDirection);
	void DebugSpawnTestShot(APlayerController* PC);

	/** Server UI controls: start/stop the match from the PC server screen. */
	void HandleServerStartMatch();
	void HandleServerStopMatch();
	/** Left-controller fire from a client: spawns the arena projectile on the server from the client's left-hand aim. */
	void HandlePlayerFire(APlayerController* PC, const FVector& Origin, const FVector& Direction);

protected:
	AEllicArenaGameState* GetArenaGS() const;
	virtual APlayerController* GetSlotPC(int32 Slot) const;
	virtual int32 FindSlot(const APlayerController* PC) const;
	virtual int32 GetSlotCount() const { return 2; }
	virtual int32 GetLanCapacity() const { return 3; }
	int32 FindFreeSlot() const;
	int32 NumRemotePlayers() const;
	EEllicSide GetSideOfSlot(int32 Slot) const;

	void EnsureLanSession();
	void ResetToWaiting(bool bRebuildGiftsNow);
	void BeginMatch();
	void FinishMatch();
	void PlacePlayersAtSpawns();
	void PlacePlayerAtSpawn(APlayerController* PC, int32 Slot);
	void RebuildGifts();
	void SpawnWanderersIfNeeded();
	void ActivateWanderers();
	void DeactivateWanderers();
	void FreezeWanderers(bool bFreeze);
	void ClearProjectiles();
	void SpawnServerSpectator();
	void SpawnServerBackdrop();
	void PlaceServerSpectatorAt(const FVector& Center);
	void UpdateServerSpectatorFly(float DeltaSeconds);
	bool ComputeServerHandFloorPoint(AEllicArenaPlayerController* APC, APawn* Pawn, const FVector& AimDirection, FVector& OutPoint) const;
	void ConfigureAllPlayerAvatars();
	void UpdateServerAvatarPoses();

	int32 ResolveShooterSlot(AActor* Proj, const FVector& SpawnLoc) const;
	void UpdateProjectiles(float DeltaSeconds);
	/** Boss-режим: снаряды-«шарики» мехбота (VRPawn) обрабатываются отдельно (AEllicBossGameMode). */
	virtual void ProcessBossProjectiles(float DeltaSeconds);
	void AwardScore(int32 ScorerSlot, int32 Points);
	void KillWanderer(AEllicWanderer* Wanderer, int32 ScorerSlot, const FVector& HitPoint);
	void KillGift(AEllicGift* Gift, const FVector& HitPoint);

	UPROPERTY()
	TObjectPtr<APlayerController> Slot0PC;

	UPROPERTY()
	TObjectPtr<APlayerController> Slot1PC;

	UPROPERTY()
	TObjectPtr<APlayerController> HostPC;

	UPROPERTY()
	TObjectPtr<AActor> ServerSpectator;

	UPROPERTY()
	TObjectPtr<AActor> ServerBackdrop;

	UPROPERTY()
	TSubclassOf<APawn> VRPawnClass;

	// Server spectator fly camera (active only while a match is running).
	bool bServerCamFlyInitialized = false;
	float ServerCamYaw = 0.0f;
	float ServerCamPitch = 0.0f;

	UPROPERTY()
	TArray<TObjectPtr<AEllicWanderer>> Wanderers;

	UPROPERTY()
	TArray<TObjectPtr<AEllicGift>> Gifts;

	struct FProjectileTrack
	{
		TWeakObjectPtr<AActor> Actor;
		FVector Prev = FVector::ZeroVector;
		FVector Start = FVector::ZeroVector;
		float Travel = 0.0f;
		float Age = 0.0f;
		int32 ShooterSlot = -1;
	};
	TMap<TWeakObjectPtr<AActor>, FProjectileTrack> Projectiles;

	bool bSessionAdjusted = false;
	FEllicLanDiscovery LanDiscovery;
	bool bLoggedUnresolvedOwner = false;
	float TestMatchDuration = 0.0f;
	float AvatarConfigTimer = 0.0f;
};
