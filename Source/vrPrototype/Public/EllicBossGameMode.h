#pragma once

#include "CoreMinimal.h"
#include "EllicArenaGameMode.h"
#include "EllicBossVisuals.h"
#include "EllicBossGameMode.generated.h"

class AEllicBossVisuals;

/**
 * Режим «Босс против зала» на копии старой круглой VR-карты (/Game/levels/BossArena — копия /Game/tester).
 *
 * Работает по старой схеме «ПК — сервер, шлем — клиент»:
 *  - ПК-хост (локальный игрок) — неподвижный сервер-наблюдатель, без VR-игрока;
 *  - шлем подключается клиентом (через меню, кнопка client / сессия LAN) и получает старого VRPawn — это босс ELLIC;
 *  - на ПК вместе с Unreal-сервером поднимается BossMode/server.py и открывается экран зала /hall;
 *  - сервер получает позу головы/взгляда и огонь пилота из шлема (ServerUpdateLeftPose / ServerSetBossFireHeld)
 *    и отправляет их в HTML на POST /api/pilot/pose;
 *  - HTML-сервер использует эти данные как управление ELLIC (броня, корпус, коробки, турели, рейтинг);
 *  - на экране пилота в шлеме показывается текущее состояние раунда из /api/sim_state (старый HUD).
 *
 * Для отладки без шлема можно запустить второй экземпляр игры клиентом на том же/другом ПК
 * (меню -> client или ClientTravel на IP сервера). Сервер HTML и Unreal-хост — только на ПК;
 * на Android/Pico сервер не запускается.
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
	virtual void Logout(AController* Exiting) override;
	virtual FString InitNewPlayer(APlayerController* NewPlayerController, const FUniqueNetIdRepl& UniqueId, const FString& Options, const FString& Portal) override;
	virtual void HandleStartingNewPlayer_Implementation(APlayerController* NewPlayer) override;
	void RecoverHeadset(APlayerController* PC);

protected:
	virtual APlayerController* GetSlotPC(int32 Slot) const override;
	virtual int32 FindSlot(const APlayerController* PC) const override;
	virtual int32 GetSlotCount() const override { return Pilots.Num(); }
	virtual int32 GetLanCapacity() const override { return 128; }

public:

	/** Boss-режим: «шарики» VRPawn (ServerFire) списывают патрон и засчитывают попадания в HTML-сервере. */
	virtual void ProcessBossProjectiles(float DeltaSeconds) override;
	void SendControlAction(const FString& Action);
	void OpenHall() const;
	const FString& GetBossPhase() const { return LastPhase; }

private:
	void StartBossWebServer();
	void LaunchLocalBossWebServer();
	void SendPilotPose(int32 Slot, float GridX, float GridY, float Yaw, bool bFire, bool bConnected = true);
	void SendPilotShot(int32 Slot, const FString& HitKind, const FString& HunterPid, int32 BoxIndex, const FVector& Start, const FVector& End);
	void RequestBossState();
	void TeleportPilotToCenter();
	void PlacePilot(int32 Slot);
	UPROPERTY() TArray<TObjectPtr<APlayerController>> Pilots;
	TArray<FString> PilotDeviceIds;
	TMap<FString, int32> DeviceSlots;
	TMap<int32, int32> PilotMagazines;
	TMap<int32, float> LastPilotBalls;
	FString HallUrl() const { return BossServerBase + TEXT("/hall"); }
	FString PoseUrl() const { return BossServerBase + TEXT("/api/pilot/pose"); }
	FString ShotUrl() const { return BossServerBase + TEXT("/api/pilot/shot"); }
	FString StateUrl() const { return BossServerBase + TEXT("/api/sim_state"); }
	FString HallCheckUrl() const { return BossServerBase + TEXT("/api/hall"); }

	// Сервер HTML-части и Unreal-хост работают на ПК (по умолчанию 127.0.0.1:8080).
	// Для сетевого клиента/шлема можно задать -BossServer=192.168.x.x:8080; шлем сам сервер не поднимает.
	FString BossServerBase = TEXT("http://127.0.0.1:8080");

	// Визуальные припасы и модели охотников (реплицируются с ПК-сервера в шлем-клиент).
	UPROPERTY()
	TObjectPtr<AEllicBossVisuals> BossVisuals;

	TArray<FBossHunterVis> PendingHunters;
	TArray<FVector> PendingSupplyBoxes; // смещения от центра арены в см (x, y, 0)
	TArray<FVector> PendingSupplySafe;
	TArray<FVector> PendingSupplyOpen;
	TArray<uint8> PendingSupplyAvailable; // boxes, then safe and open pickups; stable indices
	FString SupplySig;
	bool bSupplyUpdatePending = false;
	bool bHuntersUpdatePending = false;

	float SendTimer = 0.0f;
	float StateTimer = 0.0f;
	float Elapsed = 0.0f;
	bool bHallOpened = false;
	bool bNoBrowser = false;
	bool bLoggedBridgeFailure = false;
	bool bLoggedFirstPose = false;
	bool bLoggedFirstTick = false;
	bool bLoggedWaitingForPilot = false;
	int32 PoseInFlight = 0;
	TSet<int32> PoseSlotsInFlight;
	int32 ShotInFlight = 0;
	// Последний известный магазин пилота из HTML: при 0 патронов шарики мехбота не засчитываются.
	int32 LastPilotMag = 0;
	bool bPilotMagKnown = false;
	// Когда VRPawn шлёт реальные снаряды-«шарики», огонь из позы (hitscan HTML) не дублируем.
	float LastPilotBallSeenAt = -1000.0f;
	int32 StateInFlight = 0;
	int32 StateReqSeq = 0;
	int32 StateAppliedSeq = 0;

	FString LastPhase = TEXT("lobby");
	int32 LastRound = 0;
	int32 AppliedRound = -1;
	bool bNeedPilotReset = true;

	// Последнее состояние, полученное из HTML-сервера (для HUD сервера/пилота).
	FString HudLine1 = TEXT("Ожидание связи с сервером на ПК (Unreal + BossMode/server.py) ...");
	FString HudLine2 = TEXT("Пилот: шлем-клиент (старый VRPawn) — босс ELLIC");
};
