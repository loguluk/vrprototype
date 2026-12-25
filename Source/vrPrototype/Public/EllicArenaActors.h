#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "EllicArenaTypes.h"
#include "EllicArenaActors.generated.h"

class USceneComponent;
class UStaticMesh;
class UStaticMeshComponent;
class USkeletalMesh;
class USkeletalMeshComponent;
class UTexture2D;
class UInstancedStaticMeshComponent;
class UWidgetComponent;
class UMaterialInstanceDynamic;
class UParticleSystem;
class USoundBase;

/** Chaotic wanderer: shark-dinosaur, robot or neutral creeper. Server-authoritative, replicated. */
UCLASS()
class VRPROTOTYPE_API AEllicWanderer : public AActor
{
	GENERATED_BODY()

public:
	AEllicWanderer();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	void InitWanderer(EEllicWandererKind InKind, EEllicSide InOwnerSide);
	void ServerActivateAtRandomSpawn();
	void ServerFreeze(bool bInFrozen);
	void ServerKill(int32 ScorerSlot);
	void ServerDeactivate();

	bool IsAliveActive() const { return bActive; }
	EEllicWandererKind GetKind() const { return Kind; }
	EEllicSide GetOwnerSide() const { return OwnerSide; }
	FVector GetHitCenter() const;
	float GetHitRadius() const;
	FVector GetVisualLocation() const { return VisualLocation; }

private:
	UFUNCTION()
	void OnRep_State();

	UFUNCTION()
	void OnRep_Active();

	UFUNCTION()
	void OnRep_Kind();

	void BuildVisuals();
	void ApplyVisibility();
	FVector ChooseRandomPoint(float Radius) const;
	void PickNewTarget();

	UPROPERTY()
	TObjectPtr<USceneComponent> Root;

	UPROPERTY()
	TObjectPtr<USkeletalMeshComponent> SkelMesh;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> StaticMesh;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> HatCone;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> HatTrim;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> HatPom;

	UPROPERTY()
	TObjectPtr<USkeletalMesh> SharkMeshAsset;

	UPROPERTY()
	TObjectPtr<USkeletalMesh> RobotMeshAsset;

	UPROPERTY()
	TObjectPtr<UStaticMesh> CreeperMeshAsset;

	UPROPERTY()
	TObjectPtr<UTexture2D> RobotAlbedoTexture;

	UPROPERTY()
	TObjectPtr<UTexture2D> RobotAlbedoNclTexture;

	UPROPERTY()
	TObjectPtr<UTexture2D> CreeperTexture;

	UPROPERTY(ReplicatedUsing = OnRep_State)
	FVector VisualLocation = FVector::ZeroVector;

	UPROPERTY(ReplicatedUsing = OnRep_State)
	float VisualYaw = 0.0f;

	UPROPERTY(ReplicatedUsing = OnRep_Active)
	bool bActive = false;

	UPROPERTY(ReplicatedUsing = OnRep_Kind)
	EEllicWandererKind Kind = EEllicWandererKind::Creeper;

	UPROPERTY(Replicated)
	EEllicSide OwnerSide = EEllicSide::None;

	bool bFrozen = false;
	bool bDeadWaitingRespawn = false;
	bool bHasTarget = false;
	float RespawnAtTime = 0.0f;
	float PauseLeft = 0.0f;
	float MoveSpeed = 300.0f;
	float BobPhase = 0.0f;
	float ClientBobPhase = 0.0f;
	FVector TargetPoint = FVector::ZeroVector;
	bool bVisualBuilt = false;
};

/** Hanging New Year gift. Bottom edge is always exactly 3 m above the floor. Server-spawned, replicated. */
UCLASS()
class VRPROTOTYPE_API AEllicGift : public AActor
{
	GENERATED_BODY()

public:
	AEllicGift();

	virtual void BeginPlay() override;
	virtual void GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const override;

	void InitGift(uint8 InColorIndex, float InSize);
	FLinearColor GetGiftColor() const;
	float GetHitRadius() const { return Size * 0.62f; }

private:
	UFUNCTION()
	void OnRep_Appearance();

	void ApplyAppearance();

	UPROPERTY()
	TObjectPtr<USceneComponent> Root;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> Box;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> RibbonA;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> RibbonB;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> Bow;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> String;

	UPROPERTY(ReplicatedUsing = OnRep_Appearance)
	uint8 ColorIndex = 0;

	UPROPERTY(ReplicatedUsing = OnRep_Appearance)
	float Size = 60.0f;

	bool bAppearanceApplied = false;
};

/** Local-only festive particle burst: tinsel from gifts, firework/confetti from destroyed targets. */
UCLASS()
class VRPROTOTYPE_API AEllicOneShotFX : public AActor
{
	GENERATED_BODY()

public:
	AEllicOneShotFX();

	virtual void Tick(float DeltaSeconds) override;

	void InitBurst(const FVector& Location, const FLinearColor& PrimaryColor, EEllicFxStyle InStyle);

private:
	struct FParticle
	{
		FVector Pos = FVector::ZeroVector;
		FVector Vel = FVector::ZeroVector;
		FVector RotAxis = FVector::UpVector;
		float RotAngle = 0.0f;
		float RotSpeed = 0.0f;
		FVector BaseScale = FVector(0.08f);
		float Phase = 0.0f;
		int32 CompIndex = 0;
		int32 InstIndex = 0;
	};

	UPROPERTY()
	TObjectPtr<USceneComponent> Root;

	UPROPERTY()
	TArray<TObjectPtr<UInstancedStaticMeshComponent>> Groups;

	UPROPERTY()
	TObjectPtr<UParticleSystem> ExplosionPS;

	UPROPERTY()
	TObjectPtr<USoundBase> ExplosionSound;

	TArray<FParticle> Particles;
	EEllicFxStyle Style = EEllicFxStyle::Tinsel;
	float Age = 0.0f;
	float Duration = 3.0f;
	bool bInitialized = false;
};

/** Local-only static New Year decoration: 20 m yellow ring, floor centre mark, trees, garlands, sign, snow, calibration preview. */
UCLASS()
class VRPROTOTYPE_API AEllicArenaVisuals : public AActor
{
	GENERATED_BODY()

public:
	AEllicArenaVisuals();

	virtual void BeginPlay() override;
	virtual void Tick(float DeltaSeconds) override;

	void SetCalibrationPreview(bool bVisible, const FVector& Center, bool bValid);

private:
	void EnsureMaterials();
	void BuildArena(const FVector& Center);
	void BuildRing(UInstancedStaticMeshComponent* ISM, const FVector& Center, float Radius, int32 Segments, float Width, float HeightZ);
	void UpdateSnow(float DeltaSeconds);
	void SpawnBurst(const FVector& Location, const FLinearColor& Color, EEllicFxStyle Style);

	UPROPERTY()
	TObjectPtr<USceneComponent> Root;

	UPROPERTY()
	TObjectPtr<UInstancedStaticMeshComponent> RingISM;

	UPROPERTY()
	TObjectPtr<UInstancedStaticMeshComponent> CenterISM;

	UPROPERTY()
	TObjectPtr<UInstancedStaticMeshComponent> PreviewISM;

	UPROPERTY()
	TObjectPtr<UInstancedStaticMeshComponent> TrussISM;

	UPROPERTY()
	TObjectPtr<UInstancedStaticMeshComponent> BulbGoldISM;

	UPROPERTY()
	TObjectPtr<UInstancedStaticMeshComponent> BulbRedISM;

	UPROPERTY()
	TObjectPtr<UInstancedStaticMeshComponent> BulbIceISM;

	UPROPERTY()
	TObjectPtr<UInstancedStaticMeshComponent> TreeGreenISM;

	UPROPERTY()
	TObjectPtr<UInstancedStaticMeshComponent> TreeTrunkISM;

	UPROPERTY()
	TObjectPtr<UInstancedStaticMeshComponent> TreeStarISM;

	UPROPERTY()
	TObjectPtr<UInstancedStaticMeshComponent> OrnRedISM;

	UPROPERTY()
	TObjectPtr<UInstancedStaticMeshComponent> OrnGoldISM;

	UPROPERTY()
	TObjectPtr<UInstancedStaticMeshComponent> OrnBlueISM;

	UPROPERTY()
	TObjectPtr<UInstancedStaticMeshComponent> SnowISM;

	UPROPERTY()
	TObjectPtr<UWidgetComponent> SignPlus;

	UPROPERTY()
	TObjectPtr<UWidgetComponent> SignMinus;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> MatGold;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> MatWarmWhite;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> MatRed;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> MatGreen;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> MatBlue;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> MatBrown;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> MatSnow;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> MatPreviewGood;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> MatPreviewBad;

	UPROPERTY()
	TObjectPtr<UMaterialInstanceDynamic> MatTruss;

	FVector BuiltCenter = FVector(FLT_MAX, FLT_MAX, FLT_MAX);
	bool bBuilt = false;

	struct FSnowFlake
	{
		FVector Offset = FVector::ZeroVector;
		float Speed = 60.0f;
		float Phase = 0.0f;
		float Scale = 0.06f;
	};
	TArray<FSnowFlake> Snowflakes;

	bool bPreviewVisible = false;
	FVector PreviewCenter = FVector::ZeroVector;
	bool bPreviewValid = true;
};

/** Server-only opaque backdrop: large dark-blue room around the arena so the server
 *  spectator view is never a black void. Never spawned on headset clients, so passthrough stays visible. */
UCLASS()
class VRPROTOTYPE_API AEllicServerBackdrop : public AActor
{
	GENERATED_BODY()

public:
	AEllicServerBackdrop();

	virtual void BeginPlay() override;

private:
	void AddBox(const FVector& Center, const FVector& Size, const FLinearColor& Color);

	UPROPERTY()
	TObjectPtr<USceneComponent> Root;

	UPROPERTY()
	TArray<TObjectPtr<UStaticMeshComponent>> Parts;
};

/** Local-only short-lived tracer beam so every player sees shots (including the opponent's). */
UCLASS()
class VRPROTOTYPE_API AEllicTracerBeam : public AActor
{
	GENERATED_BODY()

public:
	AEllicTracerBeam();

	virtual void Tick(float DeltaSeconds) override;

	void InitBeam(const FVector& Start, const FVector& End, const FLinearColor& Color);

private:
	UPROPERTY()
	TObjectPtr<USceneComponent> Root;

	UPROPERTY()
	TObjectPtr<UStaticMeshComponent> Beam;

	float Age = 0.0f;
	FVector BaseScale = FVector(1.0f);
};

namespace EllicArenaFX
{
	VRPROTOTYPE_API void SpawnBurst(UWorld* World, const FVector& Location, const FLinearColor& Color, EEllicFxStyle Style);
	VRPROTOTYPE_API void SpawnTracer(UWorld* World, const FVector& Start, const FVector& End, const FLinearColor& Color);
}
