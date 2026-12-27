#include "EllicBossVisuals.h"

#include "Animation/SkeletalMeshActor.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/StaticMeshComponent.h"
#include "EllicArenaGameState.h"
#include "EllicArenaStyle.h"
#include "EllicArenaTypes.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Materials/MaterialInterface.h"
#include "Net/UnrealNetwork.h"

AEllicBossVisuals::AEllicBossVisuals()
{
	PrimaryActorTick.bCanEverTick = false;
	bReplicates = true;
	bAlwaysRelevant = true;
	SetCanBeDamaged(false);
}

void AEllicBossVisuals::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AEllicBossVisuals, Boxes);
	DOREPLIFETIME(AEllicBossVisuals, SafePickups);
	DOREPLIFETIME(AEllicBossVisuals, OpenPickups);
	DOREPLIFETIME(AEllicBossVisuals, Hunters);
}

void AEllicBossVisuals::BeginPlay()
{
	Super::BeginPlay();
	EnsureAssets();
	RefreshSupplies();
	RefreshHunters();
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

void AEllicBossVisuals::EnsureAssets()
{
	if (bAssetsReady)
	{
		return;
	}
	bAssetsReady = true;

	if (!SupplyMatBox) { SupplyMatBox = EllicArenaStyle::MakeColorMID(this, FLinearColor(1.0f, 0.80f, 0.08f, 1.0f)); }
	if (!SupplyMatSafe) { SupplyMatSafe = EllicArenaStyle::MakeColorMID(this, FLinearColor(0.13f, 0.80f, 0.38f, 1.0f)); }
	if (!SupplyMatOpen) { SupplyMatOpen = EllicArenaStyle::MakeColorMID(this, FLinearColor(0.13f, 0.83f, 0.93f, 1.0f)); }

	// Нормальная 3D-модель врага (не куб и не блочный персонаж): скелетный мех SK_ISO_Mech.
	HunterMesh = Cast<USkeletalMesh>(StaticLoadObject(USkeletalMesh::StaticClass(), nullptr, TEXT("/Game/models/SK_ISO_Mech.SK_ISO_Mech")));
	if (!HunterMesh)
	{
		HunterMesh = Cast<USkeletalMesh>(StaticLoadObject(USkeletalMesh::StaticClass(), nullptr, TEXT("/Game/blueprints/Player.Player")));
	}
	if (!HunterAlbedo)
	{
		HunterAlbedo = Cast<UTexture2D>(StaticLoadObject(UTexture2D::StaticClass(), nullptr, TEXT("/Game/models/Bake_Mech_LOD2_albedo.Bake_Mech_LOD2_albedo")));
	}
	if (!HunterAlbedoNcl)
	{
		HunterAlbedoNcl = Cast<UTexture2D>(StaticLoadObject(UTexture2D::StaticClass(), nullptr, TEXT("/Game/models/Bake_Mech_LOD2_albedo_ncl1_1.Bake_Mech_LOD2_albedo_ncl1_1")));
	}
	if (HunterMesh)
	{
		const FBoxSphereBounds B = HunterMesh->GetBounds();
		const float NativeHeight = FMath::Max(B.BoxExtent.Z * 2.0f, 1.0f);
		HunterModelScale = 175.0f / NativeHeight; // рост стрелка ~1.75 м
		HunterFloorZ = -(B.Origin.Z - B.BoxExtent.Z) * HunterModelScale; // ступни на полу арены
		UE_LOG(LogTemp, Display, TEXT("EllicBoss: enemy shooter model loaded (%s), height=%.0f cm, scale=%.3f, albedo=%s"),
			*HunterMesh->GetName(), NativeHeight * HunterModelScale, HunterModelScale,
			(HunterAlbedo || HunterAlbedoNcl) ? TEXT("yes") : TEXT("no"));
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

void AEllicBossVisuals::SetSupplies(const TArray<FVector>& InBoxes, const TArray<FVector>& InSafe, const TArray<FVector>& InOpen)
{
	if (!HasAuthority())
	{
		return;
	}
	if (Boxes == InBoxes && SafePickups == InSafe && OpenPickups == InOpen)
	{
		return;
	}
	Boxes = InBoxes;
	SafePickups = InSafe;
	OpenPickups = InOpen;
	RefreshSupplies();
	ForceNetUpdate();
	UE_LOG(LogTemp, Display, TEXT("EllicBoss: auto supplies synced: boxes=%d safe=%d open=%d"), Boxes.Num(), SafePickups.Num(), OpenPickups.Num());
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
			if (!Hunters[i].Rel.Equals(InHunters[i].Rel, 0.5f) || !FMath::IsNearlyEqual(Hunters[i].Yaw, InHunters[i].Yaw, 0.5f) || Hunters[i].bAlive != InHunters[i].bAlive)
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

void AEllicBossVisuals::RefreshSupplies()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	EnsureAssets();
	for (AActor* A : SupplyActors)
	{
		if (IsValid(A))
		{
			A->Destroy();
		}
	}
	SupplyActors.Reset();
	const FVector Center = ArenaCenter();

	auto SpawnMarker = [this, World, &Center](UStaticMesh* Mesh, const FVector& Rel, float Z, const FVector& Scale, UMaterialInstanceDynamic* Mat)
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		const FVector Loc(Center.X + Rel.X, Center.Y + Rel.Y, Z);
		AStaticMeshActor* A = World->SpawnActor<AStaticMeshActor>(AStaticMeshActor::StaticClass(), Loc, FRotator::ZeroRotator, Params);
		if (!A)
		{
			return;
		}
		A->SetReplicates(false);
		UStaticMeshComponent* Comp = A->GetStaticMeshComponent();
		if (Comp)
		{
			Comp->SetMobility(EComponentMobility::Movable);
			Comp->SetStaticMesh(Mesh);
			Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Comp->SetGenerateOverlapEvents(false);
			Comp->SetCastShadow(false);
			if (Mat) { Comp->SetMaterial(0, Mat); }
		}
		A->SetActorScale3D(Scale);
		SupplyActors.Add(A);
	};

	UStaticMesh* Cube = EllicArenaStyle::CubeMesh();
	UStaticMesh* Cylinder = EllicArenaStyle::CylinderMesh();
	UStaticMesh* Sphere = EllicArenaStyle::SphereMesh();
	for (const FVector& P : Boxes)
	{
		SpawnMarker(Cube, P, 22.5f, FVector(0.45f, 0.45f, 0.45f), SupplyMatBox);
	}
	for (const FVector& P : SafePickups)
	{
		SpawnMarker(Cylinder, P, 3.0f, FVector(0.55f, 0.55f, 0.06f), SupplyMatSafe);
		SpawnMarker(Sphere, P, 38.0f, FVector(0.16f), SupplyMatSafe);
	}
	for (const FVector& P : OpenPickups)
	{
		SpawnMarker(Cylinder, P, 3.0f, FVector(0.55f, 0.55f, 0.06f), SupplyMatOpen);
		SpawnMarker(Sphere, P, 38.0f, FVector(0.16f), SupplyMatOpen);
	}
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
			// SK_ISO_Mech нативно смотрит в +Y: -90° по yaw направляет модель вперёд по +X (как у старых роботов арены).
			Comp->SetRelativeRotation(FRotator(0.0f, -90.0f, 0.0f));
			if (HunterMesh)
			{
				Comp->SetSkeletalMesh(HunterMesh);
				// Арена без света (passthrough) — обычные материалы выглядели бы чёрными.
				// Ставим тот же самосветящийся текстурный материал, что у старого робота-аватара ELLIC.
				const int32 NumMats = Comp->GetNumMaterials();
				for (int32 MatIdx = 0; MatIdx < NumMats; ++MatIdx)
				{
					const UMaterialInterface* CurMat = Comp->GetMaterial(MatIdx);
					UTexture2D* Tex = (CurMat && CurMat->GetName().Contains(TEXT("LOD3")) && HunterAlbedoNcl) ? HunterAlbedoNcl : HunterAlbedo;
					UMaterialInstanceDynamic* MID = Tex
						? EllicArenaStyle::MakeTextureMID(this, Tex)
						: EllicArenaStyle::MakeColorMID(this, FLinearColor(1.0f, 0.55f, 0.15f, 1.0f));
					if (MID)
					{
						Comp->SetMaterial(MatIdx, MID);
					}
				}
			}
			Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Comp->SetGenerateOverlapEvents(false);
			Comp->SetCastShadow(true);
		}
		A->SetActorScale3D(FVector(HunterModelScale));
		A->SetActorHiddenInGame(true);
		HunterActors.Add(A);
	}
	while (HunterActors.Num() > Want)
	{
		AActor* A = HunterActors.Pop();
		if (IsValid(A))
		{
			A->Destroy();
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
			A->SetActorLocationAndRotation(Loc, FRotator(0.0f, H.Yaw, 0.0f), false, nullptr, ETeleportType::TeleportPhysics);
		}
	}
}
