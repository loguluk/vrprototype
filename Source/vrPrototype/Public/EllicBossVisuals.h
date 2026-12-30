#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "EllicBossVisuals.generated.h"

class ASkeletalMeshActor;
class USceneComponent;
class USkeletalMesh;
class UTexture2D;
class UMaterialInstanceDynamic;
class UMaterialInterface;
class UStaticMesh;
class UStaticMeshComponent;
class UWidgetComponent;
class UEllicHunterBarWidget;
class UTextRenderComponent;

USTRUCT()
struct FBossHunterVis
{
	GENERATED_BODY()

	UPROPERTY()
	FVector Rel = FVector::ZeroVector; // смещение от центра арены в см

	UPROPERTY()
	float Yaw = 0.0f;

	UPROPERTY()
	bool bAlive = true;

	UPROPERTY()
	int32 Hp = 0;

	UPROPERTY()
	int32 MaxHp = 0;

	UPROPERTY()
	float RespawnIn = 0.0f;

	UPROPERTY()
	float ProtectIn = 0.0f;

	UPROPERTY()
	FString Name;

	/** HTML pid охотника — нужен, чтобы засчитать попадание снаряда мехбота в /api/pilot/shot. */
	UPROPERTY()
	FString Pid;
};

USTRUCT()
struct FBossCabinState
{
	GENERATED_BODY()

	UPROPERTY() bool bActive = false;
	UPROPERTY() bool bMoving = false;
	UPROPERTY() bool bPaused = false;
	UPROPERTY() int32 Round = 0;
	UPROPERTY() int32 Slot = -1;
	UPROPERTY() FString MachineName;
	UPROPERTY() float Armor = 0.0f;
	UPROPERTY() float MaxArmor = 0.0f;
	UPROPERTY() float Hull = 0.0f;
	UPROPERTY() float MaxHull = 0.0f;
	UPROPERTY() int32 PilotMag = 0;
	UPROPERTY() int32 PilotMaxMag = 0;
	UPROPERTY() float CrewScore = 0.0f;
	UPROPERTY() float HunterScore = 0.0f;
	UPROPERTY() float Goal = 0.0f;
	UPROPERTY() float TimeLeft = 0.0f;
	UPROPERTY() FString Mode = TEXT("timed");
	UPROPERTY() FString Phase = TEXT("lobby");
};

/** Локальная составная 3D-модель припаса (коробка/точка подбора): несколько мешей на одном актёре. */
UCLASS()
class VRPROTOTYPE_API AEllicBossProp : public AActor
{
	GENERATED_BODY()

public:
	AEllicBossProp();

	virtual void Tick(float DeltaSeconds) override;

	void AddPart(UStaticMesh* Mesh, const FVector& RelLoc, const FRotator& RelRot, const FVector& RelScale, UMaterialInterface* Mat);
	void SetPickupAnimation(float InSpinSpeed, float InBobAmp, float InBobSpeed, float InPhase);

private:
	UPROPERTY() TObjectPtr<USceneComponent> Root;
	UPROPERTY() TArray<TObjectPtr<UStaticMeshComponent>> Parts;
	float SpinSpeed = 0.0f;
	float BobAmp = 0.0f;
	float BobSpeed = 0.0f;
	float BobPhase = 0.0f;
	float Age = 0.0f;
};

/**
 * Реплицируемые визуальные объекты режима «Босс против зала»:
 *  - автоматические припасы (4 коробки + 4 зелёных +1 + 4 голубых +3) в виде составных моделей;
 *  - модели охотников SK_ISO_Mech с самосветящейся текстурой, мировыми полосками HP над головами;
 *  - состояние кабины пилота (броня, корпус, патроны, цель, счёт) для HUD в шлеме.
 */
UCLASS()
class VRPROTOTYPE_API AEllicBossVisuals : public AActor
{
	GENERATED_BODY()

public:
	AEllicBossVisuals();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	void SetSupplies(const TArray<FVector>& InBoxes, const TArray<FVector>& InSafe, const TArray<FVector>& InOpen, const TArray<uint8>& InAvailable);
	void SetHunters(const TArray<FBossHunterVis>& InHunters);
	void SetCabinState(const FBossCabinState& InState);
	void SetPilotCabinStates(const TArray<FBossCabinState>& States);
	const FBossCabinState& GetCabinState(int32 Slot = -1) const;
	const TArray<FBossHunterVis>& GetHunters() const { return Hunters; }

private:
	UFUNCTION() void OnRep_Supplies();
	UFUNCTION() void OnRep_SupplyAvailability();
	UFUNCTION() void OnRep_Hunters();

	void EnsureAssets(bool bForceReload = false);
	void RefreshSupplies();
	void UpdateSupplyVisibility();
	void RefreshHunters();
	void ApplyHunterMaterials(ASkeletalMeshActor* A);
	void RebuildHunterMaterials(bool bReloadAssets);
	void VerifyHunterMaterials();
	void HandleAppEnteredForeground();
	void UpdateHunterWidgets();
	void UpdatePilotLabels();
	FVector ArenaCenter() const;
	bool GetLocalCamera(FVector& OutLoc, FRotator& OutRot) const;

	UPROPERTY(ReplicatedUsing = OnRep_Supplies) TArray<FVector> Boxes;
	UPROPERTY(ReplicatedUsing = OnRep_Supplies) TArray<FVector> SafePickups;
	UPROPERTY(ReplicatedUsing = OnRep_Supplies) TArray<FVector> OpenPickups;
	UPROPERTY(ReplicatedUsing = OnRep_SupplyAvailability) TArray<uint8> SupplyAvailable;
	UPROPERTY(ReplicatedUsing = OnRep_Hunters) TArray<FBossHunterVis> Hunters;
	UPROPERTY(Replicated) FBossCabinState CabinState;
	UPROPERTY(Replicated) TArray<FBossCabinState> PilotCabinStates;
	mutable FBossCabinState WaitingPilotState;
	UPROPERTY() TArray<TObjectPtr<UTextRenderComponent>> PilotLabels;

	UPROPERTY() TObjectPtr<USceneComponent> Root;
	UPROPERTY() TArray<TObjectPtr<AEllicBossProp>> SupplyProps;
	UPROPERTY() TArray<TObjectPtr<ASkeletalMeshActor>> HunterActors;
	UPROPERTY() TArray<TObjectPtr<UWidgetComponent>> HunterBarComps;
	UPROPERTY() TArray<TObjectPtr<UEllicHunterBarWidget>> HunterBarWidgets;

	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> SupplyMatBox;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> SupplyMatSafe;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> SupplyMatOpen;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> SupplyMatDark;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> SupplyMatSteel;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> SupplyMatBrass;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> SupplyMatWhite;
	UPROPERTY() TObjectPtr<UMaterialInstanceDynamic> SupplyMatGlow;

	UPROPERTY() TObjectPtr<USkeletalMesh> HunterMesh;
	UPROPERTY() TObjectPtr<UTexture2D> HunterAlbedo;
	UPROPERTY() TObjectPtr<UTexture2D> HunterAlbedoNcl;
	UPROPERTY() TArray<TObjectPtr<UTexture2D>> HunterSlotTextures;

	float HunterModelScale = 0.222f;
	float HunterFloorZ = 0.0f;
	bool bAssetsReady = false;
	float HunterMaterialCheckTimer = 0.0f;
	int32 PendingHunterRebuilds = 0;
	float HunterRebuildTimer = 0.0f;
	FDelegateHandle ForegroundDelegateHandle;
};
