#pragma once

#include "CoreMinimal.h"
#include "GameFramework/GameStateBase.h"
#include "EllicArenaTypes.h"
#include "EllicArenaGameState.generated.h"

class AEllicArenaVisuals;

UCLASS()
class VRPROTOTYPE_API AEllicArenaGameState : public AGameStateBase
{
	GENERATED_BODY()

public:
	AEllicArenaGameState();

	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;
	virtual void BeginPlay() override;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "ELLIC|Arena")
	EEllicArenaPhase Phase = EEllicArenaPhase::WaitingForPlayers;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "ELLIC|Arena")
	float RemainingTime = EllicArenaConst::MatchDuration;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "ELLIC|Arena")
	int32 Score0 = 0;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "ELLIC|Arena")
	int32 Score1 = 0;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "ELLIC|Arena")
	EEllicSide Side0 = EEllicSide::None;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "ELLIC|Arena")
	EEllicSide Side1 = EEllicSide::None;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "ELLIC|Arena")
	bool bSlot0Connected = false;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "ELLIC|Arena")
	bool bSlot1Connected = false;

	/** true в режиме «Босс против зала» (копия BossArena); на клиенте по нему включается масштаб робота 0.72 и босс-логика. */
	UPROPERTY(Replicated, BlueprintReadOnly, Category = "ELLIC|Arena")
	bool bBossMode = false;
	UPROPERTY(Replicated, BlueprintReadOnly, Category = "ELLIC|Arena")
	TArray<bool> BossHeadsets;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "ELLIC|Arena")
	FVector ArenaCenter = EllicArenaConst::DefaultCenter();

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "ELLIC|Arena")
	int32 PopupSerial = 0;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "ELLIC|Arena")
	int32 PopupSlot = -1;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "ELLIC|Arena")
	int32 PopupPoints = 0;

	/** Per-slot replicated left hand and robot/head transforms for remote avatars. */
	UPROPERTY(Replicated, BlueprintReadOnly, Category = "ELLIC|Arena")
	TArray<FTransform> SlotLeftHandTransforms;

	UPROPERTY(Replicated, BlueprintReadOnly, Category = "ELLIC|Arena")
	TArray<FTransform> SlotHeadTransforms;

	int32 GetScore(int32 Slot) const { return Slot == 0 ? Score0 : (Slot == 1 ? Score1 : 0); }
	EEllicSide GetSide(int32 Slot) const { return Slot == 0 ? Side0 : (Slot == 1 ? Side1 : EEllicSide::None); }
	bool IsConnected(int32 Slot) const { return Slot == 0 ? bSlot0Connected : (Slot == 1 ? bSlot1Connected : false); }
	bool IsSideTaken(EEllicSide Side, int32 ExceptSlot = -1) const;
	int32 NumConnectedPlayers() const
	{
		if (!bBossMode) return (bSlot0Connected ? 1 : 0) + (bSlot1Connected ? 1 : 0);
		int32 Count = 0;
		for (bool Connected : BossHeadsets) if (Connected) ++Count;
		return Count;
	}
	static int32 OtherSlot(int32 Slot) { return Slot == 0 ? 1 : 0; }

	FVector GetSpawnLocation(int32 Slot) const;
	FRotator GetSpawnRotation(int32 Slot) const;

	/** Local-only arena decor actor, created on server and on every client. */
	UPROPERTY(Transient)
	TObjectPtr<AEllicArenaVisuals> LocalVisuals;

	UFUNCTION(NetMulticast, Reliable)
	void MulticastBurst(FVector Location, FLinearColor Color, uint8 Style);

	UFUNCTION(NetMulticast, Reliable)
	void MulticastTracer(FVector Start, FVector End, FLinearColor Color);

private:
	void EnsureLocalVisuals();
};
