#pragma once

#include "CoreMinimal.h"
#include "EllicArenaGameMode.h"
#include "EllicBossGameMode.generated.h"

class UMaterialInstanceDynamic;
class ASkeletalMeshActor;
class USkeletalMesh;
class UTexture2D;

/**
 * Режим «Босс против зала» на копии старой круглой VR-карты (/Game/levels/BossArena — копия /Game/tester).
 *
 * Старая карта /Game/tester не изменяется. На копии используется тот же старый VR-игрок (VRPawn,
 * AEllicArenaPlayerController, круглая арена AEllicArenaVisuals), но в Boss-режиме он играет роль
 * босса ELLIC и связан с HTML-сервером BossMode:
 *  - при старте карты на ПК поднимает BossMode/server.py (если порт 8080 ещё не обслуживается)
 *    и открывает экран зала http://127.0.0.1:8080/hall (отключается флагом -BossNoBrowser);
 *    сервер и Unreal-хост работают на ПК, шлем/телефоны — только клиенты (-BossServer=IP:8080 для сети);
 *  - каждый тик отправляет позу старого VR-игрока (X/Y в сетке 32x24, yaw) и огонь на POST /api/pilot/pose;
 *  - HTML-сервер использует эти данные как управление ELLIC (броня, корпус, коробки, турели, рейтинг);
 *  - на экране пилота показывает текущее состояние раунда из /api/sim_state.
 *
 * На ПК без шлема старым VR-игроком можно управлять с клавиатуры:
 * W/S — вперёд/назад, A/D — поворот, ЛКМ/Пробел — огонь основного орудия.
 */
UCLASS()
class VRPROTOTYPE_API AEllicBossGameMode : public AEllicArenaGameMode
{
	GENERATED_BODY()

public:
	AEllicBossGameMode();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void PostLogin(APlayerController* NewPlayer) override;
	virtual void HandleStartingNewPlayer_Implementation(APlayerController* NewPlayer) override;
	virtual UClass* GetDefaultPawnClassForController_Implementation(AController* InController) override;

private:
	void StartBossWebServer();
	void SendPilotPose(float GridX, float GridY, float Yaw, bool bFire);
	void RequestBossState();
	void TeleportPilotToCenter();
	void ApplySupplyVisuals();
	void SyncHunterVisuals();
	FString HallUrl() const { return BossServerBase + TEXT("/hall"); }
	FString PoseUrl() const { return BossServerBase + TEXT("/api/pilot/pose"); }
	FString StateUrl() const { return BossServerBase + TEXT("/api/sim_state"); }
	FString HallCheckUrl() const { return BossServerBase + TEXT("/api/hall"); }

	// Сервер HTML-части и Unreal-хост работают на ПК (по умолчанию 127.0.0.1:8080).
	// Для сетевого клиента/шлема можно задать -BossServer=192.168.x.x:8080; шлем сам сервер не поднимает.
	FString BossServerBase = TEXT("http://127.0.0.1:8080");

	struct FBossHunterVis
	{
		FVector Rel = FVector::ZeroVector; // смещение от центра арены в см
		float Yaw = 0.0f;
		bool bAlive = true;
		FString Hero;
	};
	TArray<FBossHunterVis> PendingHunters;
	UPROPERTY()
	TArray<TObjectPtr<ASkeletalMeshActor>> HunterActors;
	UPROPERTY()
	TObjectPtr<USkeletalMesh> HunterMesh;
	UPROPERTY()
	TObjectPtr<UTexture2D> HunterAlbedo;
	UPROPERTY()
	TObjectPtr<UTexture2D> HunterAlbedoNcl;
	float HunterModelScale = 0.27f;
	float HunterFloorZ = 98.0f;

	UPROPERTY()
	TObjectPtr<APawn> CachedPawn;

	// Припасы, автоматически размещённые HTML-сервером на круге: визуальные маркеры в Unreal.
	UPROPERTY()
	TArray<TObjectPtr<AActor>> SupplyActors;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> SupplyMatBox;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> SupplyMatSafe;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> SupplyMatOpen;

	TArray<FVector> PendingSupplyBoxes; // смещения от центра арены в см (x, y, 0)
	TArray<FVector> PendingSupplySafe;
	TArray<FVector> PendingSupplyOpen;
	FString SupplySig;
	bool bSupplyUpdatePending = false;

	float SendTimer = 0.0f;
	float StateTimer = 0.0f;
	float Elapsed = 0.0f;
	float PilotYaw = 0.0f;
	bool bPilotInitialized = false;
	bool bInputConfigured = false;
	bool bHallOpened = false;
	bool bNoBrowser = false;
	bool bLoggedBridgeFailure = false;
	bool bLoggedFirstPose = false;
	bool bLoggedFirstTick = false;
	int32 PoseInFlight = 0;
	int32 StateInFlight = 0;
	int32 StateReqSeq = 0;
	int32 StateAppliedSeq = 0;

	FString LastPhase = TEXT("lobby");
	int32 LastRound = 0;
	int32 AppliedRound = -1;
	bool bNeedPilotReset = true;

	// Последнее состояние, полученное из HTML-сервера (для HUD пилота).
	FString HudLine1 = TEXT("Ожидание связи с сервером на ПК (Unreal + BossMode/server.py) ...");
	FString HudLine2 = TEXT("Пилот: старый VR-игрок (vrPrototype) — босс ELLIC");
};
