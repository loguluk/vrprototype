#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "EllicBossVisuals.generated.h"

class ASkeletalMeshActor;
class USkeletalMesh;
class UTexture2D;
class UMaterialInstanceDynamic;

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
};

/**
 * Реплицируемые визуальные объекты режима «Босс против зала»:
 * автоматические припасы (4 коробки + 4 зелёных +1 + 4 голубых +3) и модели охотников.
 * Создаётся на ПК-сервере, состояния (позиции/жизнь) репликуются в шлем-клиент,
 * а локальные меши (AStaticMeshActor / ASkeletalMeshActor с SK_ISO_Mech) строятся и на сервере, и на клиенте.
 * Так пилот в шлеме видит и припасы, и врагов-моделей, а не только серверный экран.
 */
UCLASS()
class VRPROTOTYPE_API AEllicBossVisuals : public AActor
{
	GENERATED_BODY()

public:
	AEllicBossVisuals();

	virtual void BeginPlay() override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	/** Вызывается на сервере из AEllicBossGameMode при обновлении /api/sim_state. */
	void SetSupplies(const TArray<FVector>& InBoxes, const TArray<FVector>& InSafe, const TArray<FVector>& InOpen);
	void SetHunters(const TArray<FBossHunterVis>& InHunters);

private:
	UFUNCTION()
	void OnRep_Supplies();

	UFUNCTION()
	void OnRep_Hunters();

	void EnsureAssets();
	void RefreshSupplies();
	void RefreshHunters();
	FVector ArenaCenter() const;

	UPROPERTY(ReplicatedUsing = OnRep_Supplies)
	TArray<FVector> Boxes;

	UPROPERTY(ReplicatedUsing = OnRep_Supplies)
	TArray<FVector> SafePickups;

	UPROPERTY(ReplicatedUsing = OnRep_Supplies)
	TArray<FVector> OpenPickups;

	UPROPERTY(ReplicatedUsing = OnRep_Hunters)
	TArray<FBossHunterVis> Hunters;

	UPROPERTY()
	TArray<TObjectPtr<AActor>> SupplyActors;

	UPROPERTY()
	TArray<TObjectPtr<ASkeletalMeshActor>> HunterActors;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> SupplyMatBox;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> SupplyMatSafe;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> SupplyMatOpen;

	UPROPERTY()
	TObjectPtr<USkeletalMesh> HunterMesh;

	UPROPERTY()
	TObjectPtr<UTexture2D> HunterAlbedo;

	UPROPERTY()
	TObjectPtr<UTexture2D> HunterAlbedoNcl;

	float HunterModelScale = 0.222f;
	float HunterFloorZ = 0.0f;
	bool bAssetsReady = false;
};
