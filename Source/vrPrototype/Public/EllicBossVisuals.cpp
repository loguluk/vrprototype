#include "EllicBossVisuals.h"
#include "Components/TextRenderComponent.h"

#include "Animation/SkeletalMeshActor.h"
#include "Blueprint/UserWidget.h"
#include "Components/SceneComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/WidgetComponent.h"
#include "EllicArenaGameState.h"
#include "EllicArenaPlayerController.h"
#include "EllicArenaStyle.h"
#include "EllicArenaTypes.h"
#include "EllicBossWidgets.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "GameFramework/PlayerController.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Misc/CoreDelegates.h"
#include "Net/UnrealNetwork.h"

// ---------------------------------------------------------------------------
// AEllicBossProp
// ---------------------------------------------------------------------------
AEllicBossProp::AEllicBossProp()
{
	PrimaryActorTick.bCanEverTick = true;
	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	RootComponent = Root;
	bReplicates = false;
	SetCanBeDamaged(false);
}

void AEllicBossProp::AddPart(UStaticMesh* Mesh, const FVector& RelLoc, const FRotator& RelRot, const FVector& RelScale, UMaterialInterface* Mat)
{
	if (!Mesh)
	{
		return;
	}
	UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(this);
	C->SetupAttachment(Root);
	C->SetStaticMesh(Mesh);
	C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	C->SetGenerateOverlapEvents(false);
	C->SetCastShadow(false);
	C->SetMobility(EComponentMobility::Movable);
	C->RegisterComponent();
	C->SetRelativeLocation(RelLoc);
	C->SetRelativeRotation(RelRot);
	C->SetRelativeScale3D(RelScale);
	if (Mat)
	{
		C->SetMaterial(0, Mat);
	}
	Parts.Add(C);
}

void AEllicBossProp::SetPickupAnimation(float InSpinSpeed, float InBobAmp, float InBobSpeed, float InPhase)
{
	SpinSpeed = InSpinSpeed;
	BobAmp = InBobAmp;
	BobSpeed = InBobSpeed;
	BobPhase = InPhase;
}

void AEllicBossProp::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	Age += DeltaSeconds;
	if (Root && BobAmp > 0.0f)
	{
		Root->SetRelativeLocation(FVector(0.0f, 0.0f, FMath::Sin(Age * BobSpeed + BobPhase) * BobAmp));
	}
	if (SpinSpeed != 0.0f)
	{
		AddActorLocalRotation(FRotator(0.0f, SpinSpeed * DeltaSeconds, 0.0f));
	}
}

// ---------------------------------------------------------------------------
// AEllicBossVisuals
// ---------------------------------------------------------------------------
AEllicBossVisuals::AEllicBossVisuals()
{
	PrimaryActorTick.bCanEverTick = true;
	bReplicates = true;
	bAlwaysRelevant = true;
	SetCanBeDamaged(false);
	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	RootComponent = Root;
}

void AEllicBossVisuals::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AEllicBossVisuals, Boxes);
	DOREPLIFETIME(AEllicBossVisuals, SafePickups);
	DOREPLIFETIME(AEllicBossVisuals, OpenPickups);
	DOREPLIFETIME(AEllicBossVisuals, SupplyAvailable);
	DOREPLIFETIME(AEllicBossVisuals, Hunters);
	DOREPLIFETIME(AEllicBossVisuals, CabinState);
	DOREPLIFETIME(AEllicBossVisuals, PilotCabinStates);
}

void AEllicBossVisuals::BeginPlay()
{
	Super::BeginPlay();
	ForegroundDelegateHandle = FCoreDelegates::ApplicationHasEnteredForegroundDelegate.AddUObject(this, &AEllicBossVisuals::HandleAppEnteredForeground);
	EnsureAssets();
	RefreshSupplies();
	RefreshHunters();
}

void AEllicBossVisuals::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (ForegroundDelegateHandle.IsValid())
	{
		FCoreDelegates::ApplicationHasEnteredForegroundDelegate.Remove(ForegroundDelegateHandle);
		ForegroundDelegateHandle.Reset();
	}
	Super::EndPlay(EndPlayReason);
}

void AEllicBossVisuals::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	UpdateHunterWidgets();
	UpdatePilotLabels();

	// PICO pause/resume (headset sleep/wake) can drop the texture parameter of our runtime MIDs;
	// rebuild them shortly after resume and verify them periodically as a safety net.
	if (PendingHunterRebuilds > 0)
	{
		HunterRebuildTimer -= DeltaSeconds;
		if (HunterRebuildTimer <= 0.0f)
		{
			--PendingHunterRebuilds;
			HunterRebuildTimer = 1.0f;
			RebuildHunterMaterials(true);
		}
	}
	HunterMaterialCheckTimer -= DeltaSeconds;
	if (HunterMaterialCheckTimer <= 0.0f)
	{
		HunterMaterialCheckTimer = 1.0f;
		VerifyHunterMaterials();
	}
}

void AEllicBossVisuals::HandleAppEnteredForeground()
{
	UE_LOG(LogTemp, Display, TEXT("EllicBoss: app entered foreground, scheduling hunter material rebuild"));
	EllicArenaStyle::ResetMaterialCache();
	PendingHunterRebuilds = 3;
	HunterRebuildTimer = 0.25f;
	HunterMaterialCheckTimer = 0.0f;
}

void AEllicBossVisuals::RebuildHunterMaterials(bool bReloadAssets)
{
	if (bReloadAssets)
	{
		EnsureAssets(true);
	}
	for (ASkeletalMeshActor* A : HunterActors)
	{
		if (IsValid(A))
		{
			ApplyHunterMaterials(A);
		}
	}
	UE_LOG(LogTemp, Display, TEXT("EllicBoss: hunter materials rebuilt (hunters=%d, mesh=%s, albedo=%s, ncl=%s)"),
		HunterActors.Num(), HunterMesh ? *HunterMesh->GetName() : TEXT("none"),
		HunterAlbedo ? *HunterAlbedo->GetName() : TEXT("none"),
		HunterAlbedoNcl ? *HunterAlbedoNcl->GetName() : TEXT("none"));
}

void AEllicBossVisuals::VerifyHunterMaterials()
{
	if (HunterActors.Num() == 0)
	{
		return;
	}
	bool bNeedsRebuild = false;
	for (ASkeletalMeshActor* A : HunterActors)
	{
		if (!IsValid(A))
		{
			continue;
		}
		USkeletalMeshComponent* Comp = A->GetSkeletalMeshComponent();
		if (!Comp)
		{
			continue;
		}
		const int32 NumMats = Comp->GetNumMaterials();
		for (int32 MatIdx = 0; MatIdx < NumMats; ++MatIdx)
		{
			UTexture2D* ExpectedTex = HunterSlotTextures.IsValidIndex(MatIdx) ? HunterSlotTextures[MatIdx].Get() : HunterAlbedo.Get();
			UMaterialInterface* CurMat = Comp->GetMaterial(MatIdx);
			UMaterialInstanceDynamic* MID = Cast<UMaterialInstanceDynamic>(CurMat);
			if (!MID)
			{
				bNeedsRebuild = true;
				break;
			}
			const UMaterialInterface* Parent = MID->Parent;
			if (ExpectedTex && Parent && Parent->GetName().Contains(TEXT("M_EllicUnlitTexture")))
			{
				UTexture* CurTex = MID->K2_GetTextureParameterValue(FName(TEXT("Tex")));
				if (CurTex != ExpectedTex)
				{
					bNeedsRebuild = true;
					break;
				}
			}
		}
		if (bNeedsRebuild)
		{
			break;
		}
	}
	if (bNeedsRebuild)
	{
		UE_LOG(LogTemp, Warning, TEXT("EllicBoss: hunter material lost texture parameter, rebuilding"));
		RebuildHunterMaterials(false);
	}
}

FVector AEllicBossVisuals::ArenaCenter() const
{
	if (UWorld* World = GetWorld())
	{
		if (AEllicArenaGameState* GS = World->GetGameState<AEllicArenaGameState>())
		{
			return GS->ArenaCenter;
		}
	}
	return EllicArenaConst::DefaultCenter();
}

bool AEllicBossVisuals::GetLocalCamera(FVector& OutLoc, FRotator& OutRot) const
{
	if (UWorld* World = GetWorld())
	{
		if (APlayerController* PC = World->GetFirstPlayerController())
		{
			PC->GetPlayerViewPoint(OutLoc, OutRot);
			return true;
		}
	}
	return false;
}

void AEllicBossVisuals::EnsureAssets(bool bForceReload)
{
	if (bAssetsReady && !bForceReload)
	{
		return;
	}
	bAssetsReady = true;

	if (!SupplyMatBox) { SupplyMatBox = EllicArenaStyle::MakeColorMID(this, FLinearColor(1.0f, 0.80f, 0.08f, 1.0f)); }
	if (!SupplyMatSafe) { SupplyMatSafe = EllicArenaStyle::MakeColorMID(this, FLinearColor(0.13f, 0.80f, 0.38f, 1.0f)); }
	if (!SupplyMatOpen) { SupplyMatOpen = EllicArenaStyle::MakeColorMID(this, FLinearColor(0.13f, 0.83f, 0.93f, 1.0f)); }
	if (!SupplyMatDark) { SupplyMatDark = EllicArenaStyle::MakeColorMID(this, FLinearColor(0.025f, 0.04f, 0.075f, 1.0f)); }
	if (!SupplyMatSteel) { SupplyMatSteel = EllicArenaStyle::MakeColorMID(this, FLinearColor(0.30f, 0.40f, 0.56f, 1.0f)); }
	if (!SupplyMatBrass) { SupplyMatBrass = EllicArenaStyle::MakeColorMID(this, FLinearColor(0.95f, 0.72f, 0.22f, 1.0f)); }
	if (!SupplyMatWhite) { SupplyMatWhite = EllicArenaStyle::MakeColorMID(this, FLinearColor(0.95f, 0.93f, 0.82f, 1.0f)); }
	if (!SupplyMatGlow) { SupplyMatGlow = EllicArenaStyle::MakeColorMID(this, FLinearColor(0.65f, 0.9f, 1.0f, 1.0f)); }

	// Нормальная 3D-модель врага (не куб): скелетный мех SK_ISO_Mech.
	if (bForceReload || !HunterMesh)
	{
		HunterMesh = Cast<USkeletalMesh>(StaticLoadObject(USkeletalMesh::StaticClass(), nullptr, TEXT("/Game/models/SK_ISO_Mech.SK_ISO_Mech")));
		if (!HunterMesh)
		{
			HunterMesh = Cast<USkeletalMesh>(StaticLoadObject(USkeletalMesh::StaticClass(), nullptr, TEXT("/Game/blueprints/Player.Player")));
		}
	}
	if (bForceReload || !HunterAlbedo)
	{
		HunterAlbedo = Cast<UTexture2D>(StaticLoadObject(UTexture2D::StaticClass(), nullptr, TEXT("/Game/models/Bake_Mech_LOD2_albedo.Bake_Mech_LOD2_albedo")));
	}
	if (bForceReload || !HunterAlbedoNcl)
	{
		HunterAlbedoNcl = Cast<UTexture2D>(StaticLoadObject(UTexture2D::StaticClass(), nullptr, TEXT("/Game/models/Bake_Mech_LOD2_albedo_ncl1_1.Bake_Mech_LOD2_albedo_ncl1_1")));
	}
	HunterSlotTextures.Reset();
	if (HunterMesh)
	{
		const TArray<FSkeletalMaterial>& MeshMats = HunterMesh->GetMaterials();
		for (int32 i = 0; i < MeshMats.Num(); ++i)
		{
			const UMaterialInterface* M = MeshMats[i].MaterialInterface;
			UTexture2D* Tex = (M && M->GetName().Contains(TEXT("LOD3")) && HunterAlbedoNcl) ? HunterAlbedoNcl.Get() : HunterAlbedo.Get();
			if (!Tex)
			{
				Tex = HunterAlbedoNcl ? HunterAlbedoNcl.Get() : HunterAlbedo.Get();
			}
			HunterSlotTextures.Add(Tex);
		}
		const FBoxSphereBounds B = HunterMesh->GetBounds();
		const float NativeHeight = FMath::Max(B.BoxExtent.Z * 2.0f, 1.0f);
		HunterModelScale = 175.0f / NativeHeight; // рост стрелка ~1.75 м
		HunterFloorZ = -(B.Origin.Z - B.BoxExtent.Z) * HunterModelScale; // ступни на полу арены
		UE_LOG(LogTemp, Display, TEXT("EllicBoss: enemy shooter model loaded (%s), height=%.0f cm, scale=%.3f, albedo=%s"),
			*HunterMesh->GetName(), NativeHeight * HunterModelScale, HunterModelScale,
			(HunterAlbedo || HunterAlbedoNcl) ? TEXT("yes") : TEXT("no"));
	}
}

void AEllicBossVisuals::ApplyHunterMaterials(ASkeletalMeshActor* A)
{
	if (!IsValid(A) || !HunterMesh)
	{
		return;
	}
	USkeletalMeshComponent* Comp = A->GetSkeletalMeshComponent();
	if (!Comp)
	{
		return;
	}
	// The skeletal mesh is the actor ROOT. Apply the -90 Z correction in RefreshHunters'
	// final actor rotation; a relative rotation here is overwritten by SetActorLocationAndRotation.
	const int32 NumMats = Comp->GetNumMaterials();
	for (int32 MatIdx = 0; MatIdx < NumMats; ++MatIdx)
	{
		UTexture2D* Tex = HunterSlotTextures.IsValidIndex(MatIdx) ? HunterSlotTextures[MatIdx].Get() : HunterAlbedo.Get();
		if (!Tex)
		{
			Tex = HunterAlbedoNcl ? HunterAlbedoNcl.Get() : HunterAlbedo.Get();
		}
		// Арена без света (passthrough) — самосветящийся текстурный материал, как у старого робота ELLIC.
		// If the texture material is unavailable, use a bright orange unlit colour instead of leaving
		// the default (white) skeletal-mesh material or a white material without the Tex parameter.
		UMaterialInterface* Mat = Tex ? EllicArenaStyle::MakeTextureMID(this, Tex) : nullptr;
		if (!Mat)
		{
			Mat = EllicArenaStyle::MakeColorMID(this, FLinearColor(1.0f, 0.45f, 0.12f, 1.0f));
		}
		if (Mat)
		{
			Comp->SetMaterial(MatIdx, Mat);
		}
	}
}

void AEllicBossVisuals::OnRep_Supplies()
{
	RefreshSupplies();
}

void AEllicBossVisuals::OnRep_Hunters()
{
	RefreshHunters();
}

void AEllicBossVisuals::OnRep_SupplyAvailability()
{
	UpdateSupplyVisibility();
}

void AEllicBossVisuals::UpdateSupplyVisibility()
{
	for (int32 i = 0; i < SupplyProps.Num(); ++i)
	{
		if (AEllicBossProp* Prop = SupplyProps[i])
		{
			const bool bAvailable = !SupplyAvailable.IsValidIndex(i) || SupplyAvailable[i] != 0;
			Prop->SetActorHiddenInGame(!bAvailable);
			Prop->SetActorTickEnabled(bAvailable);
		}
	}
}

void AEllicBossVisuals::SetSupplies(const TArray<FVector>& InBoxes, const TArray<FVector>& InSafe, const TArray<FVector>& InOpen, const TArray<uint8>& InAvailable)
{
	if (!HasAuthority())
	{
		return;
	}
	const bool bPositionsChanged = Boxes != InBoxes || SafePickups != InSafe || OpenPickups != InOpen;
	if (!bPositionsChanged && SupplyAvailable == InAvailable)
	{
		return;
	}
	Boxes = InBoxes;
	SafePickups = InSafe;
	OpenPickups = InOpen;
	SupplyAvailable = InAvailable;
	if (bPositionsChanged) RefreshSupplies();
	else UpdateSupplyVisibility();
	ForceNetUpdate();
	if (bPositionsChanged)
	{
		UE_LOG(LogTemp, Display, TEXT("EllicBoss: auto supplies synced: boxes=%d safe=%d open=%d"), Boxes.Num(), SafePickups.Num(), OpenPickups.Num());
	}
}

void AEllicBossVisuals::SetHunters(const TArray<FBossHunterVis>& InHunters)
{
	if (!HasAuthority())
	{
		return;
	}
	bool bChanged = Hunters.Num() != InHunters.Num();
	if (!bChanged)
	{
		for (int32 i = 0; i < InHunters.Num(); ++i)
		{
			const FBossHunterVis& A = Hunters[i];
			const FBossHunterVis& B = InHunters[i];
			if (!A.Rel.Equals(B.Rel, 0.5f) || !FMath::IsNearlyEqual(A.Yaw, B.Yaw, 0.5f) || A.bAlive != B.bAlive
				|| A.Hp != B.Hp || A.MaxHp != B.MaxHp || !FMath::IsNearlyEqual(A.RespawnIn, B.RespawnIn, 0.15f)
				|| !FMath::IsNearlyEqual(A.ProtectIn, B.ProtectIn, 0.15f) || A.Name != B.Name)
			{
				bChanged = true;
				break;
			}
		}
	}
	if (!bChanged)
	{
		return;
	}
	Hunters = InHunters;
	RefreshHunters();
	ForceNetUpdate();
}

void AEllicBossVisuals::SetCabinState(const FBossCabinState& InState)
{
	if (!HasAuthority())
	{
		return;
	}
	CabinState = InState;
	WaitingPilotState = InState;
	WaitingPilotState.bActive = false;
	ForceNetUpdate();
}

void AEllicBossVisuals::SetPilotCabinStates(const TArray<FBossCabinState>& States)
{
	if (!HasAuthority()) return;
	PilotCabinStates = States;
	ForceNetUpdate();
}

const FBossCabinState& AEllicBossVisuals::GetCabinState(int32 Slot) const
{
	if (Slot < 0) return CabinState;
	for (const FBossCabinState& State : PilotCabinStates) if (State.Slot == Slot) return State;
	WaitingPilotState = CabinState;
	WaitingPilotState.bActive = false;
	return WaitingPilotState;
}

void AEllicBossVisuals::UpdatePilotLabels()
{
	const AEllicArenaGameState* GS = GetWorld() ? GetWorld()->GetGameState<AEllicArenaGameState>() : nullptr;
	if (!GS) return;
	while (PilotLabels.Num() < GS->BossHeadsets.Num())
	{
		UTextRenderComponent* Label = NewObject<UTextRenderComponent>(this);
		Label->SetupAttachment(Root);
		Label->SetHorizontalAlignment(EHTA_Center);
		Label->SetWorldSize(20.0f);
		Label->SetTextRenderColor(FColor::Cyan);
		Label->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Label->RegisterComponent();
		PilotLabels.Add(Label);
	}
	FVector Camera; FRotator Rotation;
	const bool bCamera = GetLocalCamera(Camera, Rotation);
	const AEllicArenaPlayerController* Local = GetWorld() ? Cast<AEllicArenaPlayerController>(GetWorld()->GetFirstPlayerController()) : nullptr;
	for (int32 Slot = 0; Slot < PilotLabels.Num(); ++Slot)
	{
		UTextRenderComponent* Label = PilotLabels[Slot];
		const bool bShow = GS->BossHeadsets.IsValidIndex(Slot) && GS->BossHeadsets[Slot]
			&& GS->SlotHeadTransforms.IsValidIndex(Slot) && (!Local || Local->GetArenaSlot() != Slot);
		Label->SetVisibility(bShow);
		if (!bShow) continue;
		Label->SetText(FText::FromString(FString::Printf(TEXT("ELLIC № %d"), Slot + 1)));
		const FVector Location = GS->SlotHeadTransforms[Slot].GetLocation() + FVector(0, 0, 130.0f);
		Label->SetWorldLocation(Location);
		if (bCamera) Label->SetWorldRotation((Camera - Location).Rotation());
	}
}

void AEllicBossVisuals::RefreshSupplies()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	EnsureAssets();
	for (AEllicBossProp* A : SupplyProps)
	{
		if (IsValid(A))
		{
			A->Destroy();
		}
	}
	SupplyProps.Reset();
	const FVector Center = ArenaCenter();

	auto SpawnProp = [this, World, &Center](const FVector& Rel, float Spin = 0.0f, float BobAmp = 0.0f, float BobSpeed = 0.0f, float Phase = 0.0f) -> AEllicBossProp*
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		AEllicBossProp* P = World->SpawnActor<AEllicBossProp>(AEllicBossProp::StaticClass(), FVector(Center.X + Rel.X, Center.Y + Rel.Y, Center.Z), FRotator::ZeroRotator, Params);
		if (P)
		{
			P->SetReplicates(false);
			P->SetPickupAnimation(Spin, BobAmp, BobSpeed, Phase);
			SupplyProps.Add(P);
		}
		return P;
	};

	UStaticMesh* Cube = EllicArenaStyle::CubeMesh();
	UStaticMesh* Cylinder = EllicArenaStyle::CylinderMesh();
	UStaticMesh* Sphere = EllicArenaStyle::SphereMesh();

	// Жёлтые коробки экипажа: ящик с тёмной рамой, замком, патронами сверху и светящейся площадкой.
	for (const FVector& P : Boxes)
	{
		AEllicBossProp* Prop = SpawnProp(P, 0.0f, 0.0f, 0.0f, 0.0f);
		if (!Prop) continue;
		Prop->AddPart(Cylinder, FVector(0, 0, 1.2f), FRotator::ZeroRotator, FVector(0.64f, 0.64f, 0.024f), SupplyMatBox);
		Prop->AddPart(Cylinder, FVector(0, 0, 2.2f), FRotator::ZeroRotator, FVector(0.50f, 0.50f, 0.03f), SupplyMatDark);
		Prop->AddPart(Cube, FVector(0, 0, 20.0f), FRotator::ZeroRotator, FVector(0.42f, 0.42f, 0.34f), SupplyMatBox);
		Prop->AddPart(Cube, FVector(0, 0, 3.2f), FRotator::ZeroRotator, FVector(0.46f, 0.46f, 0.062f), SupplyMatDark);
		Prop->AddPart(Cube, FVector(0, 0, 37.0f), FRotator::ZeroRotator, FVector(0.46f, 0.46f, 0.062f), SupplyMatDark);
		for (int32 sx = -1; sx <= 1; sx += 2)
		{
			for (int32 sy = -1; sy <= 1; sy += 2)
			{
				Prop->AddPart(Cube, FVector(sx * 19.5f, sy * 19.5f, 20.0f), FRotator::ZeroRotator, FVector(0.052f, 0.052f, 0.34f), SupplyMatDark);
				Prop->AddPart(Sphere, FVector(sx * 19.5f, sy * 19.5f, 40.5f), FRotator::ZeroRotator, FVector(0.07f), SupplyMatBrass);
			}
		}
		Prop->AddPart(Cube, FVector(0, 0, 41.2f), FRotator::ZeroRotator, FVector(0.35f, 0.35f, 0.055f), SupplyMatDark);
		Prop->AddPart(Cube, FVector(0, 0, 43.0f), FRotator::ZeroRotator, FVector(0.08f, 0.37f, 0.025f), SupplyMatBrass);
		Prop->AddPart(Cube, FVector(21.6f, 0, 20.0f), FRotator::ZeroRotator, FVector(0.025f, 0.24f, 0.12f), SupplyMatWhite);
		Prop->AddPart(Cube, FVector(23.0f, 0, 20.0f), FRotator::ZeroRotator, FVector(0.018f, 0.15f, 0.055f), SupplyMatDark);
		for (int32 i = -1; i <= 1; ++i)
		{
			const float BX = static_cast<float>(i) * 10.5f;
			Prop->AddPart(Cylinder, FVector(BX, 0, 50.0f), FRotator::ZeroRotator, FVector(0.105f, 0.105f, 0.16f), SupplyMatBrass);
			Prop->AddPart(Sphere, FVector(BX, 0, 59.0f), FRotator::ZeroRotator, FVector(0.085f), SupplyMatBox);
		}
	}

	// Точки подбора +1 (зелёные) / +3 (голубые): площадка, колонна, светящаяся сфера и орбитальные огни.
	auto SpawnPickup = [this, &SpawnProp, Cube, Cylinder, Sphere](const FVector& P, bool bOpen, int32 Index)
	{
		UMaterialInstanceDynamic* Col = bOpen ? SupplyMatOpen.Get() : SupplyMatSafe.Get();
		AEllicBossProp* Prop = SpawnProp(P, bOpen ? 55.0f : 38.0f, bOpen ? 3.0f : 2.0f, bOpen ? 2.4f : 1.9f, static_cast<float>(Index) * 1.37f);
		if (!Prop) return;
		Prop->AddPart(Cylinder, FVector(0, 0, 1.5f), FRotator::ZeroRotator, FVector(0.62f, 0.62f, 0.03f), SupplyMatDark);
		Prop->AddPart(Cylinder, FVector(0, 0, 3.2f), FRotator::ZeroRotator, FVector(0.50f, 0.50f, 0.032f), Col);
		Prop->AddPart(Cylinder, FVector(0, 0, 4.7f), FRotator::ZeroRotator, FVector(0.30f, 0.30f, 0.03f), SupplyMatGlow);
		Prop->AddPart(Cylinder, FVector(0, 0, 9.0f), FRotator::ZeroRotator, FVector(0.20f, 0.20f, 0.10f), SupplyMatSteel);
		Prop->AddPart(Cylinder, FVector(0, 0, 24.0f), FRotator::ZeroRotator, FVector(0.055f, 0.055f, 0.30f), SupplyMatSteel);
		Prop->AddPart(Cylinder, FVector(0, 0, 37.0f), FRotator::ZeroRotator, FVector(0.17f, 0.17f, 0.055f), SupplyMatDark);
		Prop->AddPart(Sphere, FVector(0, 0, 47.0f), FRotator::ZeroRotator, FVector(0.26f), Col);
		Prop->AddPart(Sphere, FVector(0, 0, 47.0f), FRotator::ZeroRotator, FVector(0.15f), SupplyMatWhite);
		Prop->AddPart(Cylinder, FVector(0, 0, 47.0f), FRotator(0.0f, 0.0f, 0.0f), FVector(0.42f, 0.42f, 0.025f), Col);
		for (int32 k = 0; k < 2; ++k)
		{
			const float A = (bOpen ? 0.0f : 1.57f) + static_cast<float>(k) * 3.14159f;
			Prop->AddPart(Sphere, FVector(FMath::Cos(A) * 25.0f, FMath::Sin(A) * 25.0f, 47.0f), FRotator::ZeroRotator, FVector(0.09f), SupplyMatGlow);
		}
		Prop->AddPart(Cube, FVector(0, 0, 47.0f), FRotator(45.0f, 45.0f, 45.0f), FVector(0.13f, 0.13f, 0.13f), SupplyMatWhite);
	};
	for (int32 i = 0; i < SafePickups.Num(); ++i) { SpawnPickup(SafePickups[i], false, i); }
	for (int32 i = 0; i < OpenPickups.Num(); ++i) { SpawnPickup(OpenPickups[i], true, i + 4); }
	UpdateSupplyVisibility();
}

void AEllicBossVisuals::RefreshHunters()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	EnsureAssets();

	const int32 Want = Hunters.Num();
	while (HunterActors.Num() < Want)
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		ASkeletalMeshActor* A = World->SpawnActor<ASkeletalMeshActor>(ASkeletalMeshActor::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, Params);
		if (!A)
		{
			break;
		}
		A->SetReplicates(false);
		USkeletalMeshComponent* Comp = A->GetSkeletalMeshComponent();
		if (Comp)
		{
			Comp->SetMobility(EComponentMobility::Movable);
			if (HunterMesh)
			{
				Comp->SetSkeletalMesh(HunterMesh);
				ApplyHunterMaterials(A);
			}
			Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Comp->SetGenerateOverlapEvents(false);
			Comp->SetCastShadow(true);
		}
		A->SetActorScale3D(FVector(HunterModelScale));
		A->SetActorHiddenInGame(true);
		HunterActors.Add(A);

		// Мировая полоска HP над головой охотника (видна всем: ПК-наблюдателю и шлему).
		// Крепится к корню AEllicBossVisuals, а не к актёру-охотнику: при смерти охотника его меш
		// скрывается, а полоска должна оставаться на месте и показывать таймер возрождения.
		UWidgetComponent* Bar = NewObject<UWidgetComponent>(this, *FString::Printf(TEXT("HunterHpBar_%d"), HunterBarComps.Num()));
		Bar->SetupAttachment(Root);
		Bar->RegisterComponent();
		Bar->SetWidgetSpace(EWidgetSpace::World);
		Bar->SetDrawSize(FVector2D(640.0f, 220.0f));
		Bar->SetBlendMode(EWidgetBlendMode::Transparent);
		Bar->SetBackgroundColor(FLinearColor(0.0f, 0.0f, 0.0f, 0.0f));
		Bar->SetTwoSided(true);
		Bar->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Bar->SetGenerateOverlapEvents(false);
		Bar->SetCastShadow(false);
		Bar->SetUsingAbsoluteLocation(true);
		Bar->SetUsingAbsoluteRotation(true);
		Bar->SetUsingAbsoluteScale(true);
		Bar->SetWorldScale3D(FVector(0.2f));
		UEllicHunterBarWidget* W = CreateWidget<UEllicHunterBarWidget>(GetWorld(), UEllicHunterBarWidget::StaticClass());
		Bar->SetWidget(W);
		Bar->SetVisibility(true, true);
		HunterBarComps.Add(Bar);
		HunterBarWidgets.Add(W);
	}
	while (HunterActors.Num() > Want)
	{
		AActor* A = HunterActors.Pop();
		if (IsValid(A))
		{
			A->Destroy();
		}
		if (HunterBarComps.Num() > 0)
		{
			UWidgetComponent* Bar = HunterBarComps.Pop();
			if (IsValid(Bar))
			{
				Bar->DestroyComponent();
			}
		}
		if (HunterBarWidgets.Num() > 0)
		{
			HunterBarWidgets.Pop();
		}
	}

	const FVector Center = ArenaCenter();
	for (int32 i = 0; i < Want && i < HunterActors.Num(); ++i)
	{
		ASkeletalMeshActor* A = HunterActors[i];
		if (!IsValid(A))
		{
			continue;
		}
		const FBossHunterVis& H = Hunters[i];
		A->SetActorHiddenInGame(!H.bAlive);
		if (H.bAlive)
		{
			const FVector Loc(Center.X + H.Rel.X, Center.Y + H.Rel.Y, Center.Z + HunterFloorZ);
			A->SetActorLocationAndRotation(Loc, FRotator(0.0f, H.Yaw - 90.0f, 0.0f), false, nullptr, ETeleportType::TeleportPhysics);
		}
	}
	UpdateHunterWidgets();
}

void AEllicBossVisuals::UpdateHunterWidgets()
{
	FVector CamLoc = FVector::ZeroVector;
	FRotator CamRot = FRotator::ZeroRotator;
	const bool bHasCam = GetLocalCamera(CamLoc, CamRot);
	const FVector Center = ArenaCenter();
	for (int32 i = 0; i < HunterActors.Num() && i < HunterBarComps.Num() && i < HunterBarWidgets.Num(); ++i)
	{
		UWidgetComponent* Bar = HunterBarComps[i];
		UEllicHunterBarWidget* W = HunterBarWidgets[i];
		ASkeletalMeshActor* A = HunterActors[i];
		if (!IsValid(Bar) || !IsValid(A))
		{
			continue;
		}
		if (Hunters.IsValidIndex(i) && W)
		{
			const FBossHunterVis& H = Hunters[i];
			W->SetHunterData(H.Name, H.Hp, H.MaxHp, H.bAlive, H.RespawnIn, H.ProtectIn);
		}
		// Позиция берётся из реплицированных данных охотника (Rel), а не из актёра: если модель убита,
		// полоска остаётся на последнем месте и показывает таймер возрождения.
		const FBossHunterVis* H = Hunters.IsValidIndex(i) ? &Hunters[i] : nullptr;
		const FVector Rel = H ? H->Rel : FVector::ZeroVector;
		const FVector BarLoc(Center.X + Rel.X, Center.Y + Rel.Y, Center.Z + 224.0f);
		FRotator BarRot(0.0f, 0.0f, 0.0f);
		float BarScale = 0.2f;
		if (bHasCam)
		{
			BarRot = (CamLoc - BarLoc).Rotation();
			BarRot.Roll = 0.0f;
			// Примерно постоянный угловой размер: ~110-200 см ширины в зависимости от дистанции.
			const float Dist = FVector::Dist(CamLoc, BarLoc);
			BarScale = FMath::Clamp(Dist * 0.00018f, 0.17f, 0.32f);
		}
		Bar->SetWorldLocationAndRotation(BarLoc, BarRot);
		Bar->SetWorldScale3D(FVector(BarScale));
		Bar->SetVisibility(true, true);
	}
}
