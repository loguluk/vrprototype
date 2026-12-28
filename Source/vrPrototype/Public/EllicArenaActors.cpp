#include "EllicArenaActors.h"
#include "EllicArenaGameState.h"
#include "EllicArenaStyle.h"
#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Components/WidgetComponent.h"
#include "EllicArenaWidgets.h"
#include "Engine/StaticMesh.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "Engine/Engine.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Particles/ParticleSystem.h"
#include "Sound/SoundBase.h"
#include "Kismet/GameplayStatics.h"
#include "Net/UnrealNetwork.h"
#include "UObject/ConstructorHelpers.h"

// ---------------------------------------------------------------------------
// AEllicWanderer
// ---------------------------------------------------------------------------

AEllicWanderer::AEllicWanderer()
{
	PrimaryActorTick.bCanEverTick = true;
	bReplicates = true;
	bAlwaysRelevant = true;
	SetCanBeDamaged(false);
	NetUpdateFrequency = 30.0f;
	MinNetUpdateFrequency = 15.0f;

	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	RootComponent = Root;

	SkelMesh = CreateDefaultSubobject<USkeletalMeshComponent>(TEXT("SkelMesh"));
	SkelMesh->SetupAttachment(Root);
	SkelMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	SkelMesh->SetGenerateOverlapEvents(false);
	SkelMesh->SetCastShadow(false);
	SkelMesh->SetVisibility(false);

	StaticMesh = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("StaticMesh"));
	StaticMesh->SetupAttachment(Root);
	StaticMesh->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	StaticMesh->SetGenerateOverlapEvents(false);
	StaticMesh->SetCastShadow(false);
	StaticMesh->SetVisibility(false);

	HatCone = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("HatCone"));
	HatCone->SetupAttachment(Root);
	HatCone->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	HatCone->SetGenerateOverlapEvents(false);
	HatCone->SetCastShadow(false);
	HatCone->SetVisibility(false);

	HatTrim = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("HatTrim"));
	HatTrim->SetupAttachment(Root);
	HatTrim->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	HatTrim->SetGenerateOverlapEvents(false);
	HatTrim->SetCastShadow(false);
	HatTrim->SetVisibility(false);

	HatPom = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("HatPom"));
	HatPom->SetupAttachment(Root);
	HatPom->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	HatPom->SetGenerateOverlapEvents(false);
	HatPom->SetCastShadow(false);
	HatPom->SetVisibility(false);

	// Hard references via FObjectFinder so the cooker always includes these meshes.
	static ConstructorHelpers::FObjectFinder<USkeletalMesh> SharkFinder(TEXT("/Game/models/SM_mosasaurus_highpoly_Mesh_0_SkelMesh.SM_mosasaurus_highpoly_Mesh_0_SkelMesh"));
	if (SharkFinder.Succeeded())
	{
		SharkMeshAsset = SharkFinder.Object;
	}
	static ConstructorHelpers::FObjectFinder<USkeletalMesh> RobotFinder(TEXT("/Game/models/SK_ISO_Mech.SK_ISO_Mech"));
	if (RobotFinder.Succeeded())
	{
		RobotMeshAsset = RobotFinder.Object;
	}
	static ConstructorHelpers::FObjectFinder<UStaticMesh> CreeperFinder(TEXT("/Game/Model/Creeper1.Creeper1"));
	if (CreeperFinder.Succeeded())
	{
		CreeperMeshAsset = CreeperFinder.Object;
	}
	// Hard texture references so the cooker always includes the albedo maps used by the
	// self-lit material instances (creeper and AI robot are otherwise almost black because
	// the arena has no lights and their original materials only light via the base pass).
	static ConstructorHelpers::FObjectFinder<UTexture2D> RobotAlbedoFinder(TEXT("/Game/models/Bake_Mech_LOD2_albedo.Bake_Mech_LOD2_albedo"));
	if (RobotAlbedoFinder.Succeeded())
	{
		RobotAlbedoTexture = RobotAlbedoFinder.Object;
	}
	static ConstructorHelpers::FObjectFinder<UTexture2D> RobotAlbedoNclFinder(TEXT("/Game/models/Bake_Mech_LOD2_albedo_ncl1_1.Bake_Mech_LOD2_albedo_ncl1_1"));
	if (RobotAlbedoNclFinder.Succeeded())
	{
		RobotAlbedoNclTexture = RobotAlbedoNclFinder.Object;
	}
	static ConstructorHelpers::FObjectFinder<UTexture2D> CreeperTexFinder(TEXT("/Game/creeper.creeper"));
	if (CreeperTexFinder.Succeeded())
	{
		CreeperTexture = CreeperTexFinder.Object;
	}
}

void AEllicWanderer::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AEllicWanderer, VisualLocation);
	DOREPLIFETIME(AEllicWanderer, VisualYaw);
	DOREPLIFETIME(AEllicWanderer, bActive);
	DOREPLIFETIME(AEllicWanderer, Kind);
	DOREPLIFETIME(AEllicWanderer, OwnerSide);
}

void AEllicWanderer::BeginPlay()
{
	Super::BeginPlay();
	BuildVisuals();
	if (HasAuthority())
	{
		SetActorLocation(VisualLocation);
		SetActorRotation(FRotator(0.0f, VisualYaw, 0.0f));
	}
	ApplyVisibility();
}

void AEllicWanderer::InitWanderer(EEllicWandererKind InKind, EEllicSide InOwnerSide)
{
	Kind = InKind;
	OwnerSide = InOwnerSide;
	BuildVisuals();
	ApplyVisibility();
}

void AEllicWanderer::BuildVisuals()
{
	UMaterialInstanceDynamic* MatHatRed = EllicArenaStyle::MakeColorMID(this, FLinearColor(0.92f, 0.06f, 0.06f, 1.0f));
	UMaterialInstanceDynamic* MatHatWhite = EllicArenaStyle::MakeColorMID(this, FLinearColor(0.95f, 0.96f, 1.0f, 1.0f));

	SkelMesh->SetVisibility(false);
	StaticMesh->SetVisibility(false);
	SkelMesh->SetRelativeLocation(FVector::ZeroVector);
	SkelMesh->SetRelativeRotation(FRotator::ZeroRotator);
	StaticMesh->SetRelativeLocation(FVector::ZeroVector);
	StaticMesh->SetRelativeRotation(FRotator::ZeroRotator);

	float TopZ = 120.0f;

	if (Kind == EEllicWandererKind::Shark)
	{
		USkeletalMesh* Mesh = SharkMeshAsset;
		if (Mesh)
		{
			SkelMesh->SetSkeletalMeshAsset(Mesh);
			const FBoxSphereBounds B = Mesh->GetBounds();
			const float S = 1.5f;
			const float Bottom = (B.Origin.Z - B.BoxExtent.Z) * S;
			const float Top = (B.Origin.Z + B.BoxExtent.Z) * S;
			SkelMesh->SetRelativeScale3D(FVector(S, S, S));
			SkelMesh->SetRelativeRotation(FRotator(0.0f, 90.0f, 0.0f));
			SkelMesh->SetRelativeLocation(FVector(0.0f, 0.0f, -Bottom));
			SkelMesh->SetVisibility(true);
			TopZ = Top - Bottom;
		}
	}
	else if (Kind == EEllicWandererKind::Robot)
	{
		USkeletalMesh* Mesh = RobotMeshAsset;
		if (Mesh)
		{
			SkelMesh->SetSkeletalMeshAsset(Mesh);
			const FBoxSphereBounds B = Mesh->GetBounds();
			const float S = 0.22f;
			const float Bottom = (B.Origin.Z - B.BoxExtent.Z) * S;
			const float Top = (B.Origin.Z + B.BoxExtent.Z) * S;
			SkelMesh->SetRelativeScale3D(FVector(S, S, S));
			// The mech mesh faces +Y natively: yaw -90 turns it to face actor +X (same convention
			// as the original hero/ai blueprints), so it moves and aims forward.
			SkelMesh->SetRelativeRotation(FRotator(0.0f, -90.0f, 0.0f));
			SkelMesh->SetRelativeLocation(FVector(0.0f, 0.0f, -Bottom));
			SkelMesh->SetVisibility(true);
			// Self-lit textured MID: the arena is unlit/passthrough, a lit material renders black.
			const int32 NumMats = SkelMesh->GetNumMaterials();
			for (int32 MatIdx = 0; MatIdx < NumMats; ++MatIdx)
			{
				const UMaterialInterface* CurMat = SkelMesh->GetMaterial(MatIdx);
				UTexture2D* Tex = RobotAlbedoTexture;
				if (CurMat && CurMat->GetName().Contains(TEXT("LOD3")) && RobotAlbedoNclTexture)
				{
					Tex = RobotAlbedoNclTexture;
				}
				if (UMaterialInstanceDynamic* TexMID = EllicArenaStyle::MakeTextureMID(this, Tex))
				{
					SkelMesh->SetMaterial(MatIdx, TexMID);
				}
			}
			TopZ = Top - Bottom;
		}
	}
	else
	{
		UStaticMesh* Mesh = CreeperMeshAsset;
		if (Mesh)
		{
			StaticMesh->SetStaticMesh(Mesh);
			const FBoxSphereBounds B = Mesh->GetBounds();
			// Same proportions as the original creeper blueprint (5.0 x 4.75 x 5.5).
			const FVector S(5.0f, 4.75f, 5.5f);
			const float Bottom = (B.Origin.Z - B.BoxExtent.Z) * S.Z;
			const float Top = (B.Origin.Z + B.BoxExtent.Z) * S.Z;
			StaticMesh->SetRelativeScale3D(S);
			// Creeper face is on native +Y; yaw -90 aligns its face with actor +X (movement dir).
			StaticMesh->SetRelativeRotation(FRotator(0.0f, -90.0f, 0.0f));
			StaticMesh->SetRelativeLocation(FVector(0.0f, 0.0f, -Bottom));
			StaticMesh->SetVisibility(true);
			if (UMaterialInstanceDynamic* TexMID = EllicArenaStyle::MakeTextureMID(this, CreeperTexture))
			{
				StaticMesh->SetMaterial(0, TexMID);
			}
			TopZ = Top - Bottom;
		}
	}

	// Decorative Santa hat: does not affect hit detection.
	const float HatH = FMath::Clamp(TopZ * 0.34f, 34.0f, 58.0f);
	const float BaseDiameter = HatH * 0.95f;
	HatCone->SetStaticMesh(EllicArenaStyle::ConeMesh());
	HatCone->SetRelativeScale3D(FVector(BaseDiameter / 100.0f, BaseDiameter / 100.0f, HatH / 100.0f));
	HatCone->SetRelativeLocation(FVector(0.0f, 0.0f, TopZ + HatH * 0.5f - 3.0f));
	HatCone->SetMaterial(0, MatHatRed);
	HatCone->SetVisibility(true);

	HatTrim->SetStaticMesh(EllicArenaStyle::CylinderMesh());
	HatTrim->SetRelativeScale3D(FVector(BaseDiameter * 1.08f / 100.0f, BaseDiameter * 1.08f / 100.0f, 0.09f));
	HatTrim->SetRelativeLocation(FVector(0.0f, 0.0f, TopZ - 2.0f));
	HatTrim->SetMaterial(0, MatHatWhite);
	HatTrim->SetVisibility(true);

	HatPom->SetStaticMesh(EllicArenaStyle::SphereMesh());
	HatPom->SetRelativeScale3D(FVector(0.16f, 0.16f, 0.16f));
	HatPom->SetRelativeLocation(FVector(0.0f, 0.0f, TopZ + HatH + 1.0f));
	HatPom->SetMaterial(0, MatHatWhite);
	HatPom->SetVisibility(true);

	bVisualBuilt = true;
}

void AEllicWanderer::ApplyVisibility()
{
	SetActorHiddenInGame(!bActive);
	if (bActive)
	{
		if (Kind == EEllicWandererKind::Creeper)
		{
			SkelMesh->SetVisibility(false);
			StaticMesh->SetVisibility(true);
		}
		else
		{
			SkelMesh->SetVisibility(true);
			StaticMesh->SetVisibility(false);
		}
		HatCone->SetVisibility(true);
		HatTrim->SetVisibility(true);
		HatPom->SetVisibility(true);
	}
}

FVector AEllicWanderer::ChooseRandomPoint(float Radius) const
{
	FVector Center = EllicArenaConst::DefaultCenter();
	if (UWorld* World = GetWorld())
	{
		if (const AEllicArenaGameState* GS = World->GetGameState<AEllicArenaGameState>())
		{
			Center = GS->ArenaCenter;
		}
	}
	Center.Z = 0.0f;
	const float Angle = FMath::FRandRange(0.0f, 2.0f * PI);
	const float R = FMath::Sqrt(FMath::FRand()) * FMath::Max(0.0f, Radius - 150.0f);
	return Center + FVector(FMath::Cos(Angle) * R, FMath::Sin(Angle) * R, 0.0f);
}

void AEllicWanderer::PickNewTarget()
{
	TargetPoint = ChooseRandomPoint(EllicArenaConst::RoamRadius);
	bHasTarget = true;
	if (Kind == EEllicWandererKind::Creeper)
	{
		MoveSpeed = FMath::FRandRange(280.0f, 370.0f);
	}
	else
	{
		MoveSpeed = FMath::FRandRange(250.0f, 340.0f);
	}
}

void AEllicWanderer::ServerActivateAtRandomSpawn()
{
	if (!HasAuthority())
	{
		return;
	}
	VisualLocation = ChooseRandomPoint(EllicArenaConst::SpawnRadius);
	VisualLocation.Z = 0.0f;
	VisualYaw = FMath::FRandRange(0.0f, 360.0f);
	TargetPoint = FVector::ZeroVector;
	bHasTarget = false;
	bDeadWaitingRespawn = false;
	bFrozen = false;
	bActive = true;
	PauseLeft = FMath::FRandRange(0.05f, 0.8f);
	RespawnAtTime = 0.0f;
	SetActorLocation(VisualLocation);
	SetActorRotation(FRotator(0.0f, VisualYaw, 0.0f));
	ApplyVisibility();
	ForceNetUpdate();
}

void AEllicWanderer::ServerFreeze(bool bInFrozen)
{
	if (HasAuthority())
	{
		bFrozen = bInFrozen;
	}
}

void AEllicWanderer::ServerDeactivate()
{
	if (!HasAuthority())
	{
		return;
	}
	bActive = false;
	bDeadWaitingRespawn = false;
	bHasTarget = false;
	bFrozen = false;
	ApplyVisibility();
	ForceNetUpdate();
}

void AEllicWanderer::ServerKill(int32 ScorerSlot)
{
	if (!HasAuthority() || !bActive)
	{
		return;
	}
	bActive = false;
	bDeadWaitingRespawn = true;
	bHasTarget = false;
	RespawnAtTime = GetWorld() ? (GetWorld()->GetTimeSeconds() + EllicArenaConst::RespawnDelay) : 0.0f;
	ApplyVisibility();
	ForceNetUpdate();
}

FVector AEllicWanderer::GetHitCenter() const
{
	float Z = 75.0f;
	if (Kind == EEllicWandererKind::Robot)
	{
		Z = 100.0f;
	}
	else if (Kind == EEllicWandererKind::Creeper)
	{
		Z = 65.0f;
	}
	return VisualLocation + FVector(0.0f, 0.0f, Z);
}

float AEllicWanderer::GetHitRadius() const
{
	switch (Kind)
	{
	case EEllicWandererKind::Shark: return 165.0f;
	case EEllicWandererKind::Robot: return 160.0f;
	default: return 85.0f;
	}
}

void AEllicWanderer::OnRep_State()
{
	// Client interpolation is done in Tick. When inactive simply keep the authoritative position.
	if (!HasAuthority() && !bActive)
	{
		SetActorLocation(VisualLocation);
		SetActorRotation(FRotator(0.0f, VisualYaw, 0.0f));
	}
}

void AEllicWanderer::OnRep_Active()
{
	ApplyVisibility();
	if (bActive && !HasAuthority())
	{
		SetActorLocation(VisualLocation);
		SetActorRotation(FRotator(0.0f, VisualYaw, 0.0f));
	}
}

void AEllicWanderer::OnRep_Kind()
{
	BuildVisuals();
}

void AEllicWanderer::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	if (HasAuthority())
	{
		const float Now = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
		if (bActive && !bFrozen)
		{
			if (PauseLeft > 0.0f)
			{
				PauseLeft -= DeltaSeconds;
			}
			else
			{
				if (!bHasTarget)
				{
					PickNewTarget();
				}
				const FVector2D Delta(TargetPoint.X - VisualLocation.X, TargetPoint.Y - VisualLocation.Y);
				const float Dist = Delta.Size();
				if (Dist < 25.0f)
				{
					bHasTarget = false;
					PauseLeft = FMath::FRandRange(0.25f, 0.95f);
				}
				else
				{
					const FVector Dir(Delta.X / FMath::Max(Dist, 1.0f), Delta.Y / FMath::Max(Dist, 1.0f), 0.0f);
					const float Step = FMath::Min(MoveSpeed * DeltaSeconds, Dist);
					VisualLocation += Dir * Step;
					VisualLocation.Z = 0.0f;
					const float TargetYaw = Dir.Rotation().Yaw;
					VisualYaw = FMath::FixedTurn(VisualYaw, TargetYaw, 160.0f * DeltaSeconds);
					SetActorLocation(VisualLocation);
					SetActorRotation(FRotator(0.0f, VisualYaw, 0.0f));
				}
			}
		}
		else if (bDeadWaitingRespawn && !bActive)
		{
			if (const AEllicArenaGameState* GS = GetWorld() ? GetWorld()->GetGameState<AEllicArenaGameState>() : nullptr)
			{
				if (GS->Phase == EEllicArenaPhase::Playing && Now >= RespawnAtTime)
				{
					ServerActivateAtRandomSpawn();
				}
			}
		}
	}
	else if (bActive)
	{
		const FVector NewLoc = FMath::VInterpTo(GetActorLocation(), VisualLocation, DeltaSeconds, 12.0f);
		SetActorLocation(NewLoc);
		const FRotator NewRot = FMath::RInterpTo(GetActorRotation(), FRotator(0.0f, VisualYaw, 0.0f), DeltaSeconds, 10.0f);
		SetActorRotation(NewRot);
	}
}

// ---------------------------------------------------------------------------
// AEllicGift
// ---------------------------------------------------------------------------

AEllicGift::AEllicGift()
{
	PrimaryActorTick.bCanEverTick = false;
	bReplicates = true;
	bAlwaysRelevant = true;
	SetCanBeDamaged(false);
	NetUpdateFrequency = 30.0f;

	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	RootComponent = Root;

	auto MakeMesh = [this](const TCHAR* Name, UStaticMesh* InMesh) -> UStaticMeshComponent*
	{
		UStaticMeshComponent* C = CreateDefaultSubobject<UStaticMeshComponent>(Name);
		C->SetupAttachment(Root);
		C->SetStaticMesh(InMesh);
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->SetGenerateOverlapEvents(false);
		C->SetCastShadow(false);
		C->SetMobility(EComponentMobility::Movable);
		return C;
	};

	UStaticMesh* Cube = EllicArenaStyle::CubeMesh();
	UStaticMesh* Sphere = EllicArenaStyle::SphereMesh();
	UStaticMesh* Cylinder = EllicArenaStyle::CylinderMesh();

	Box = MakeMesh(TEXT("Box"), Cube);
	RibbonA = MakeMesh(TEXT("RibbonA"), Cube);
	RibbonB = MakeMesh(TEXT("RibbonB"), Cube);
	Bow = MakeMesh(TEXT("Bow"), Sphere);
	String = MakeMesh(TEXT("String"), Cylinder);
}

void AEllicGift::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AEllicGift, ColorIndex);
	DOREPLIFETIME(AEllicGift, Size);
}

void AEllicGift::BeginPlay()
{
	Super::BeginPlay();
	ApplyAppearance();
}

void AEllicGift::InitGift(uint8 InColorIndex, float InSize)
{
	ColorIndex = InColorIndex % 6;
	Size = FMath::Clamp(InSize, 42.0f, 82.0f);
	ApplyAppearance();
	ForceNetUpdate();
}

FLinearColor AEllicGift::GetGiftColor() const
{
	static const FLinearColor Palette[6] = {
		FLinearColor(0.92f, 0.07f, 0.07f, 1.0f), // red
		FLinearColor(0.04f, 0.62f, 0.18f, 1.0f), // green
		FLinearColor(0.08f, 0.30f, 0.95f, 1.0f), // blue
		FLinearColor(1.00f, 0.64f, 0.05f, 1.0f), // gold
		FLinearColor(0.55f, 0.14f, 0.85f, 1.0f), // purple
		FLinearColor(0.05f, 0.78f, 0.84f, 1.0f)  // cyan
	};
	return Palette[FMath::Clamp<int32>(ColorIndex, 0, 5)];
}

void AEllicGift::ApplyAppearance()
{
	const float S = FMath::Clamp(Size, 42.0f, 82.0f);
	UMaterialInstanceDynamic* BoxMat = EllicArenaStyle::MakeColorMID(this, GetGiftColor());
	UMaterialInstanceDynamic* RibbonMat = EllicArenaStyle::MakeColorMID(this, FLinearColor(1.0f, 0.78f, 0.16f, 1.0f));
	UMaterialInstanceDynamic* StringMat = EllicArenaStyle::MakeColorMID(this, FLinearColor(0.95f, 0.92f, 0.82f, 1.0f));

	Box->SetRelativeLocation(FVector::ZeroVector);
	Box->SetRelativeScale3D(FVector(S / 100.0f));
	Box->SetMaterial(0, BoxMat);

	RibbonA->SetRelativeLocation(FVector::ZeroVector);
	RibbonA->SetRelativeScale3D(FVector(S * 1.02f / 100.0f, S * 0.13f / 100.0f, S * 1.02f / 100.0f));
	RibbonA->SetMaterial(0, RibbonMat);

	RibbonB->SetRelativeLocation(FVector::ZeroVector);
	RibbonB->SetRelativeScale3D(FVector(S * 0.13f / 100.0f, S * 1.02f / 100.0f, S * 1.02f / 100.0f));
	RibbonB->SetMaterial(0, RibbonMat);

	Bow->SetRelativeLocation(FVector(0.0f, 0.0f, S * 0.5f + S * 0.06f));
	Bow->SetRelativeScale3D(FVector(S * 0.32f / 100.0f, S * 0.22f / 100.0f, S * 0.16f / 100.0f));
	Bow->SetMaterial(0, RibbonMat);

	// String goes up to the virtual ceiling at GiftHangTopZ. The gift actor centre is at GiftBottomZ + S/2.
	const float StringLen = FMath::Max(20.0f, EllicArenaConst::GiftHangTopZ - (EllicArenaConst::GiftBottomZ + S));
	String->SetRelativeLocation(FVector(0.0f, 0.0f, 175.0f));
	String->SetRelativeScale3D(FVector(0.014f, 0.014f, StringLen / 100.0f));
	String->SetMaterial(0, StringMat);

	bAppearanceApplied = true;
}

void AEllicGift::OnRep_Appearance()
{
	ApplyAppearance();
}

// ---------------------------------------------------------------------------
// AEllicOneShotFX
// ---------------------------------------------------------------------------

AEllicOneShotFX::AEllicOneShotFX()
{
	PrimaryActorTick.bCanEverTick = true;
	bReplicates = false;

	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	RootComponent = Root;

	for (int32 i = 0; i < 5; ++i)
	{
		const FName Name(*FString::Printf(TEXT("Group%d"), i));
		UInstancedStaticMeshComponent* ISM = CreateDefaultSubobject<UInstancedStaticMeshComponent>(Name);
		ISM->SetupAttachment(Root);
		ISM->SetStaticMesh(EllicArenaStyle::CubeMesh());
		ISM->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		ISM->SetGenerateOverlapEvents(false);
		ISM->SetCastShadow(false);
		ISM->SetMobility(EComponentMobility::Movable);
		Groups.Add(ISM);
	}

	static ConstructorHelpers::FObjectFinder<UParticleSystem> PSPath(TEXT("/Game/StarterContent/Particles/P_Explosion.P_Explosion"));
	if (PSPath.Succeeded())
	{
		ExplosionPS = PSPath.Object;
	}
	static ConstructorHelpers::FObjectFinder<USoundBase> SoundPath(TEXT("/Game/blueprints/enemy/creeper-explosion-sound_DBz9mpkw.creeper-explosion-sound_DBz9mpkw"));
	if (SoundPath.Succeeded())
	{
		ExplosionSound = SoundPath.Object;
	}
}

void AEllicOneShotFX::InitBurst(const FVector& Location, const FLinearColor& PrimaryColor, EEllicFxStyle InStyle)
{
	Style = InStyle;
	Age = 0.0f;
	bInitialized = true;
	Duration = (Style == EEllicFxStyle::Tinsel) ? 3.2f : 2.0f;

	FLinearColor Palette[5];
	Palette[0] = PrimaryColor;
	Palette[1] = FLinearColor(1.0f, 0.78f, 0.16f, 1.0f);
	Palette[2] = FLinearColor(0.95f, 0.12f, 0.10f, 1.0f);
	Palette[3] = FLinearColor(0.08f, 0.70f, 0.25f, 1.0f);
	Palette[4] = (Style == EEllicFxStyle::Tinsel) ? FLinearColor(0.95f, 0.96f, 1.0f, 1.0f) : FLinearColor(0.15f, 0.45f, 1.0f, 1.0f);

	for (int32 g = 0; g < Groups.Num(); ++g)
	{
		UInstancedStaticMeshComponent* ISM = Groups[g];
		if (!ISM)
		{
			continue;
		}
		ISM->ClearInstances();
		ISM->SetMaterial(0, EllicArenaStyle::MakeColorMID(this, Palette[g]));
	}

	Particles.Reset();
	const int32 Count = (Style == EEllicFxStyle::Tinsel) ? 100 : 110;
	Particles.Reserve(Count);

	for (int32 i = 0; i < Count; ++i)
	{
		FParticle P;
		P.CompIndex = i % Groups.Num();
		P.InstIndex = 0;
		P.Phase = FMath::FRandRange(0.0f, 2.0f * PI);
		P.RotAxis = FMath::VRand();
		P.RotAngle = FMath::FRandRange(0.0f, 2.0f * PI);
		P.RotSpeed = FMath::FRandRange(-8.0f, 8.0f);

		FVector Scale;
		if (Style == EEllicFxStyle::Tinsel)
		{
			// Long sparkling tinsel strips pouring out of the gift and falling down.
			const float Ang = FMath::FRandRange(0.0f, 2.0f * PI);
			const float R = FMath::FRandRange(0.0f, 26.0f);
			P.Pos = Location + FVector(FMath::Cos(Ang) * R, FMath::Sin(Ang) * R, FMath::FRandRange(-15.0f, 20.0f));
			P.Vel = FVector(FMath::Cos(Ang), FMath::Sin(Ang), 0.0f) * FMath::FRandRange(35.0f, 175.0f);
			P.Vel.Z = FMath::FRandRange(-60.0f, 70.0f);
			Scale = FVector(0.022f, 0.007f, FMath::FRandRange(0.16f, 0.32f));
		}
		else
		{
			// Festive firework / confetti burst.
			FVector Dir = FMath::VRand();
			Dir.Z = FMath::Abs(Dir.Z) * 0.75f + 0.25f;
			Dir.Normalize();
			P.Pos = Location + Dir * FMath::FRandRange(5.0f, 25.0f);
			P.Vel = Dir * FMath::FRandRange(260.0f, 680.0f);
			const float Sz = FMath::FRandRange(0.055f, 0.10f);
			Scale = FVector(Sz, Sz, Sz * FMath::FRandRange(0.6f, 1.2f));
		}
		P.BaseScale = Scale;

		if (Groups.IsValidIndex(P.CompIndex) && Groups[P.CompIndex])
		{
			P.InstIndex = Groups[P.CompIndex]->AddInstance(FTransform(FQuat(P.RotAxis, P.RotAngle), P.Pos, Scale), true);
			Particles.Add(P);
		}
	}

	if (Style == EEllicFxStyle::Firework && GetWorld())
	{
		if (ExplosionPS)
		{
			UGameplayStatics::SpawnEmitterAtLocation(GetWorld(), ExplosionPS, Location, FRotator::ZeroRotator, FVector(0.9f), true);
		}
		if (ExplosionSound)
		{
			UGameplayStatics::PlaySoundAtLocation(GetWorld(), ExplosionSound, Location, 0.65f, 1.0f);
		}
	}
}

void AEllicOneShotFX::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!bInitialized)
	{
		return;
	}
	Age += DeltaSeconds;
	if (Age >= Duration)
	{
		Destroy();
		return;
	}

	const float Fade = FMath::Clamp((Duration - Age) / 0.45f, 0.0f, 1.0f);
	const float Grav = (Style == EEllicFxStyle::Tinsel) ? 260.0f : 540.0f;
	const float Drag = (Style == EEllicFxStyle::Tinsel) ? 1.1f : 1.7f;

	for (int32 i = 0; i < Particles.Num(); ++i)
	{
		FParticle& P = Particles[i];
		P.Vel.Z -= Grav * DeltaSeconds;
		P.Vel *= FMath::Exp(-Drag * DeltaSeconds);
		if (Style == EEllicFxStyle::Tinsel)
		{
			P.Vel.X += FMath::Sin(Age * 5.0f + P.Phase) * 95.0f * DeltaSeconds;
			P.Vel.Y += FMath::Cos(Age * 4.3f + P.Phase) * 95.0f * DeltaSeconds;
		}
		P.Pos += P.Vel * DeltaSeconds;
		if (P.Pos.Z < 2.0f)
		{
			P.Pos.Z = 2.0f;
			P.Vel = FVector(0.0f, 0.0f, 0.0f);
		}
		P.RotAngle += P.RotSpeed * DeltaSeconds;
		FVector ScaleVec = P.BaseScale;
		if (Style == EEllicFxStyle::Tinsel)
		{
			ScaleVec.Z = FMath::Max(0.012f, ScaleVec.Z * Fade);
		}
		else
		{
			ScaleVec = P.BaseScale * Fade;
		}
		if (Groups.IsValidIndex(P.CompIndex) && Groups[P.CompIndex])
		{
			const FTransform T(FQuat(P.RotAxis, P.RotAngle), P.Pos, ScaleVec);
			Groups[P.CompIndex]->UpdateInstanceTransform(P.InstIndex, T, true, false, true);
		}
	}
	for (UInstancedStaticMeshComponent* ISM : Groups)
	{
		if (ISM)
		{
			ISM->MarkRenderStateDirty();
		}
	}
}

// ---------------------------------------------------------------------------
// AEllicArenaVisuals
// ---------------------------------------------------------------------------

AEllicArenaVisuals::AEllicArenaVisuals()
{
	PrimaryActorTick.bCanEverTick = true;
	bReplicates = false;

	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	RootComponent = Root;

	auto MakeISM = [this](const TCHAR* Name, UStaticMesh* Mesh) -> UInstancedStaticMeshComponent*
	{
		UInstancedStaticMeshComponent* ISM = CreateDefaultSubobject<UInstancedStaticMeshComponent>(Name);
		ISM->SetupAttachment(Root);
		ISM->SetStaticMesh(Mesh);
		ISM->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		ISM->SetGenerateOverlapEvents(false);
		ISM->SetCastShadow(false);
		ISM->SetMobility(EComponentMobility::Movable);
		return ISM;
	};

	UStaticMesh* Cube = EllicArenaStyle::CubeMesh();
	UStaticMesh* Sphere = EllicArenaStyle::SphereMesh();
	UStaticMesh* Cylinder = EllicArenaStyle::CylinderMesh();
	UStaticMesh* Cone = EllicArenaStyle::ConeMesh();

	RingISM = MakeISM(TEXT("RingISM"), Cube);
	CenterISM = MakeISM(TEXT("CenterISM"), Cube);
	PreviewISM = MakeISM(TEXT("PreviewISM"), Cube);
	TrussISM = MakeISM(TEXT("TrussISM"), Cube);
	BulbGoldISM = MakeISM(TEXT("BulbGoldISM"), Sphere);
	BulbRedISM = MakeISM(TEXT("BulbRedISM"), Sphere);
	BulbIceISM = MakeISM(TEXT("BulbIceISM"), Sphere);
	TreeGreenISM = MakeISM(TEXT("TreeGreenISM"), Cone);
	TreeTrunkISM = MakeISM(TEXT("TreeTrunkISM"), Cylinder);
	TreeStarISM = MakeISM(TEXT("TreeStarISM"), Sphere);
	OrnRedISM = MakeISM(TEXT("OrnRedISM"), Sphere);
	OrnGoldISM = MakeISM(TEXT("OrnGoldISM"), Sphere);
	OrnBlueISM = MakeISM(TEXT("OrnBlueISM"), Sphere);
	SnowISM = MakeISM(TEXT("SnowISM"), Sphere);

	auto MakeSign = [this](const TCHAR* Name) -> UWidgetComponent*
	{
		UWidgetComponent* Sign = CreateDefaultSubobject<UWidgetComponent>(Name);
		Sign->SetupAttachment(Root);
		Sign->SetWidgetClass(UEllicSignWidget::StaticClass());
		Sign->SetWidgetSpace(EWidgetSpace::World);
		Sign->SetDrawSize(FVector2D(1100.0f, 170.0f));
		Sign->SetBlendMode(EWidgetBlendMode::Transparent);
		Sign->SetBackgroundColor(FLinearColor(0.0f, 0.0f, 0.0f, 0.0f));
		Sign->SetTwoSided(true);
		Sign->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Sign->SetCastShadow(false);
		Sign->SetRelativeScale3D(FVector(0.65f));
		return Sign;
	};
	SignPlus = MakeSign(TEXT("SignPlus"));
	SignMinus = MakeSign(TEXT("SignMinus"));
}

void AEllicArenaVisuals::EnsureMaterials()
{
	if (MatGold)
	{
		return;
	}
	MatGold = EllicArenaStyle::MakeColorMID(this, FLinearColor(1.0f, 0.78f, 0.15f, 1.0f));
	MatWarmWhite = EllicArenaStyle::MakeColorMID(this, FLinearColor(1.0f, 0.94f, 0.80f, 1.0f));
	MatRed = EllicArenaStyle::MakeColorMID(this, FLinearColor(0.95f, 0.10f, 0.08f, 1.0f));
	MatGreen = EllicArenaStyle::MakeColorMID(this, FLinearColor(0.03f, 0.52f, 0.16f, 1.0f));
	MatBlue = EllicArenaStyle::MakeColorMID(this, FLinearColor(0.10f, 0.38f, 1.0f, 1.0f));
	MatBrown = EllicArenaStyle::MakeColorMID(this, FLinearColor(0.28f, 0.15f, 0.06f, 1.0f));
	MatSnow = EllicArenaStyle::MakeColorMID(this, FLinearColor(0.82f, 0.90f, 1.0f, 1.0f));
	MatPreviewGood = EllicArenaStyle::MakeColorMID(this, FLinearColor(1.0f, 0.86f, 0.22f, 1.0f));
	MatPreviewBad = EllicArenaStyle::MakeColorMID(this, FLinearColor(1.0f, 0.12f, 0.10f, 1.0f));
	MatTruss = EllicArenaStyle::MakeColorMID(this, FLinearColor(0.50f, 0.38f, 0.16f, 1.0f));

	auto SetMat = [](UInstancedStaticMeshComponent* ISM, UMaterialInterface* Mat)
	{
		if (ISM && Mat)
		{
			ISM->SetMaterial(0, Mat);
		}
	};
	SetMat(RingISM, MatGold);
	SetMat(CenterISM, MatGold);
	SetMat(PreviewISM, MatPreviewGood);
	SetMat(TrussISM, MatTruss);
	SetMat(BulbGoldISM, MatGold);
	SetMat(BulbRedISM, MatRed);
	SetMat(BulbIceISM, MatWarmWhite);
	SetMat(TreeGreenISM, MatGreen);
	SetMat(TreeTrunkISM, MatBrown);
	SetMat(TreeStarISM, MatGold);
	SetMat(OrnRedISM, MatRed);
	SetMat(OrnGoldISM, MatGold);
	SetMat(OrnBlueISM, MatBlue);
	SetMat(SnowISM, MatSnow);
}

void AEllicArenaVisuals::BeginPlay()
{
	Super::BeginPlay();
	EnsureMaterials();
	BuildArena(EllicArenaConst::DefaultCenter());
	UE_LOG(LogTemp, Log, TEXT("EllicArena: local arena visuals built (netmode=%d center=%.0f,%.0f,%.0f ring=%d)"),
		static_cast<int32>(GetNetMode()), EllicArenaConst::DefaultCenter().X, EllicArenaConst::DefaultCenter().Y, EllicArenaConst::DefaultCenter().Z,
		RingISM ? RingISM->GetInstanceCount() : -1);
}

void AEllicArenaVisuals::BuildRing(UInstancedStaticMeshComponent* ISM, const FVector& Center, float Radius, int32 Segments, float Width, float HeightZ)
{
	if (!ISM)
	{
		return;
	}
	ISM->ClearInstances();
	const float SegLen = 2.0f * PI * Radius / FMath::Max(1, Segments);
	for (int32 i = 0; i < Segments; ++i)
	{
		const float Ang = 2.0f * PI * static_cast<float>(i) / static_cast<float>(Segments);
		const FVector Pos(Center.X + FMath::Cos(Ang) * Radius, Center.Y + FMath::Sin(Ang) * Radius, HeightZ);
		const float YawDeg = FMath::RadiansToDegrees(Ang) + 90.0f;
		const FTransform T(FRotator(0.0f, YawDeg, 0.0f), Pos, FVector(SegLen * 1.04f / 100.0f, Width / 100.0f, 0.025f));
		ISM->AddInstance(T, true);
	}
}

void AEllicArenaVisuals::BuildArena(const FVector& Center)
{
	EnsureMaterials();
	const FVector C(Center.X, Center.Y, 0.0f);

	// Main 20 m yellow ring and the centre medallion.
	BuildRing(RingISM, C, EllicArenaConst::ArenaRadius, 144, 14.0f, 1.5f);

	if (CenterISM)
	{
		CenterISM->ClearInstances();
		const float InnerR = 115.0f;
		const int32 Segs = 32;
		const float SegLen = 2.0f * PI * InnerR / Segs;
		for (int32 i = 0; i < Segs; ++i)
		{
			const float Ang = 2.0f * PI * static_cast<float>(i) / Segs;
			const FVector Pos(C.X + FMath::Cos(Ang) * InnerR, C.Y + FMath::Sin(Ang) * InnerR, 1.6f);
			CenterISM->AddInstance(FTransform(FRotator(0.0f, FMath::RadiansToDegrees(Ang) + 90.0f, 0.0f), Pos, FVector(SegLen * 1.04f / 100.0f, 0.07f, 0.025f)), true);
		}
		CenterISM->AddInstance(FTransform(FRotator::ZeroRotator, C + FVector(0.0f, 0.0f, 1.6f), FVector(2.2f, 0.06f, 0.025f)), true);
		CenterISM->AddInstance(FTransform(FRotator(0.0f, 90.0f, 0.0f), C + FVector(0.0f, 0.0f, 1.6f), FVector(2.2f, 0.06f, 0.025f)), true);
		CenterISM->AddInstance(FTransform(FRotator::ZeroRotator, C + FVector(0.0f, 0.0f, 2.0f), FVector(0.16f, 0.16f, 0.05f)), true);
	}

	// Virtual ceiling truss grid at 6.5 m, so gifts visibly hang from above without a solid ceiling.
	if (TrussISM)
	{
		TrussISM->ClearInstances();
		const float TrussZ = EllicArenaConst::GiftHangTopZ;
		const float Offsets[6] = { -900.0f, -540.0f, -180.0f, 180.0f, 540.0f, 900.0f };
		for (float D : Offsets)
		{
			TrussISM->AddInstance(FTransform(FRotator::ZeroRotator, C + FVector(0.0f, D, TrussZ), FVector(22.0f, 0.045f, 0.045f)), true);
			TrussISM->AddInstance(FTransform(FRotator::ZeroRotator, C + FVector(D, 0.0f, TrussZ), FVector(0.045f, 22.0f, 0.045f)), true);
		}
		BuildRing(TrussISM, C, 1100.0f, 80, 7.0f, 636.0f);
	}

	// Warm bulbs along the overhead hoop.
	if (BulbGoldISM) { BulbGoldISM->ClearInstances(); }
	if (BulbRedISM) { BulbRedISM->ClearInstances(); }
	if (BulbIceISM) { BulbIceISM->ClearInstances(); }
	const int32 BulbCount = 72;
	for (int32 i = 0; i < BulbCount; ++i)
	{
		const float Ang = 2.0f * PI * static_cast<float>(i) / BulbCount;
		const FVector Pos(C.X + FMath::Cos(Ang) * 1100.0f, C.Y + FMath::Sin(Ang) * 1100.0f, 626.0f);
		UInstancedStaticMeshComponent* Target = (i % 3 == 0) ? BulbRedISM : ((i % 3 == 1) ? BulbGoldISM : BulbIceISM);
		if (Target)
		{
			Target->AddInstance(FTransform(FRotator::ZeroRotator, Pos, FVector(0.16f)), true);
		}
	}

	// Trees, ornaments and tree lights.
	if (TreeGreenISM) { TreeGreenISM->ClearInstances(); }
	if (TreeTrunkISM) { TreeTrunkISM->ClearInstances(); }
	if (TreeStarISM) { TreeStarISM->ClearInstances(); }
	if (OrnRedISM) { OrnRedISM->ClearInstances(); }
	if (OrnGoldISM) { OrnGoldISM->ClearInstances(); }
	if (OrnBlueISM) { OrnBlueISM->ClearInstances(); }

	for (int32 Side = -1; Side <= 1; Side += 2)
	{
		const FVector TreeC = C + FVector(0.0f, Side * 1550.0f, 0.0f);
		if (TreeTrunkISM)
		{
			TreeTrunkISM->AddInstance(FTransform(FRotator::ZeroRotator, TreeC + FVector(0.0f, 0.0f, 60.0f), FVector(0.26f, 0.26f, 1.2f)), true);
		}
		if (TreeGreenISM)
		{
			TreeGreenISM->AddInstance(FTransform(FRotator::ZeroRotator, TreeC + FVector(0.0f, 0.0f, 190.0f), FVector(3.2f, 3.2f, 1.7f)), true);
			TreeGreenISM->AddInstance(FTransform(FRotator::ZeroRotator, TreeC + FVector(0.0f, 0.0f, 310.0f), FVector(2.5f, 2.5f, 1.5f)), true);
			TreeGreenISM->AddInstance(FTransform(FRotator::ZeroRotator, TreeC + FVector(0.0f, 0.0f, 420.0f), FVector(1.7f, 1.7f, 1.35f)), true);
		}
		if (TreeStarISM)
		{
			TreeStarISM->AddInstance(FTransform(FRotator::ZeroRotator, TreeC + FVector(0.0f, 0.0f, 525.0f), FVector(0.46f)), true);
		}

		struct FOrnTier { float Z; float R; int32 Count; };
		const FOrnTier Tiers[3] = { {150.0f, 118.0f, 8}, {270.0f, 96.0f, 8}, {390.0f, 62.0f, 6} };
		for (int32 t = 0; t < 3; ++t)
		{
			for (int32 k = 0; k < Tiers[t].Count; ++k)
			{
				const float Ang = 2.0f * PI * static_cast<float>(k) / Tiers[t].Count + Side * 0.3f + t * 0.4f;
				const FVector Pos = TreeC + FVector(FMath::Cos(Ang) * Tiers[t].R, FMath::Sin(Ang) * Tiers[t].R, Tiers[t].Z);
				UInstancedStaticMeshComponent* Target = ((k + t) % 3 == 0) ? OrnRedISM : (((k + t) % 3 == 1) ? OrnGoldISM : OrnBlueISM);
				if (Target)
				{
					Target->AddInstance(FTransform(FRotator::ZeroRotator, Pos, FVector(0.17f)), true);
				}
			}
		}

		// Spiral light garland on each tree.
		const int32 TreeBulbs = 22;
		for (int32 k = 0; k < TreeBulbs; ++k)
		{
			const float T = static_cast<float>(k) / static_cast<float>(TreeBulbs - 1);
			const float Z = 130.0f + 330.0f * T;
			const float R = 122.0f * (1.0f - T) + 36.0f * T + 10.0f;
			const float Ang = 2.0f * PI * 2.5f * T + Side * 0.7f;
			const FVector Pos = TreeC + FVector(FMath::Cos(Ang) * R, FMath::Sin(Ang) * R, Z);
			UInstancedStaticMeshComponent* Target = (k % 3 == 0) ? BulbRedISM : ((k % 3 == 1) ? BulbGoldISM : BulbIceISM);
			if (Target)
			{
				Target->AddInstance(FTransform(FRotator::ZeroRotator, Pos, FVector(0.11f)), true);
			}
		}
	}

	// New Year signs at both ends (each player sees one facing them from the spawn edge).
	if (SignPlus)
	{
		SignPlus->SetRelativeLocation(C + FVector(1650.0f, 0.0f, 430.0f));
		SignPlus->SetRelativeRotation(FRotator(0.0f, 180.0f, 0.0f));
		SignPlus->SetRelativeScale3D(FVector(0.65f));
		SignPlus->SetVisibility(true);
	}
	if (SignMinus)
	{
		SignMinus->SetRelativeLocation(C + FVector(-1650.0f, 0.0f, 430.0f));
		SignMinus->SetRelativeRotation(FRotator(0.0f, 0.0f, 0.0f));
		SignMinus->SetRelativeScale3D(FVector(0.65f));
		SignMinus->SetVisibility(true);
	}

	// Snowflakes.
	if (Snowflakes.Num() == 0)
	{
		Snowflakes.Reserve(90);
		for (int32 i = 0; i < 90; ++i)
		{
			FSnowFlake F;
			F.Offset = FVector(FMath::FRandRange(-1300.0f, 1300.0f), FMath::FRandRange(-1300.0f, 1300.0f), FMath::FRandRange(0.0f, 650.0f));
			F.Speed = FMath::FRandRange(45.0f, 95.0f);
			F.Phase = FMath::FRandRange(0.0f, 2.0f * PI);
			F.Scale = FMath::FRandRange(0.035f, 0.07f);
			Snowflakes.Add(F);
		}
	}
	if (SnowISM)
	{
		SnowISM->ClearInstances();
		for (int32 i = 0; i < Snowflakes.Num(); ++i)
		{
			const FSnowFlake& F = Snowflakes[i];
			SnowISM->AddInstance(FTransform(FRotator::ZeroRotator, C + F.Offset, FVector(F.Scale)), true);
		}
	}

	BuiltCenter = C;
	bBuilt = true;

	if (bPreviewVisible)
	{
		SetCalibrationPreview(true, PreviewCenter, bPreviewValid);
	}
	else if (PreviewISM)
	{
		PreviewISM->ClearInstances();
	}
}

void AEllicArenaVisuals::SetCalibrationPreview(bool bVisible, const FVector& Center, bool bValid)
{
	bPreviewVisible = bVisible;
	PreviewCenter = FVector(Center.X, Center.Y, 0.0f);
	bPreviewValid = bValid;
	if (!PreviewISM)
	{
		return;
	}
	if (!bVisible || !bValid)
	{
		PreviewISM->ClearInstances();
		return;
	}
	EnsureMaterials();
	if (MatPreviewGood)
	{
		PreviewISM->SetMaterial(0, MatPreviewGood);
	}
	BuildRing(PreviewISM, PreviewCenter, EllicArenaConst::ArenaRadius, 144, 10.0f, 2.2f);
}

void AEllicArenaVisuals::UpdateSnow(float DeltaSeconds)
{
	if (!SnowISM || Snowflakes.Num() == 0)
	{
		return;
	}
	const float Time = GetWorld() ? GetWorld()->GetTimeSeconds() : 0.0f;
	for (int32 i = 0; i < Snowflakes.Num(); ++i)
	{
		FSnowFlake& F = Snowflakes[i];
		F.Offset.Z -= F.Speed * DeltaSeconds;
		if (F.Offset.Z < 0.0f)
		{
			F.Offset.Z += 650.0f;
			F.Offset.X = FMath::FRandRange(-1300.0f, 1300.0f);
			F.Offset.Y = FMath::FRandRange(-1300.0f, 1300.0f);
		}
		FVector Pos = BuiltCenter + F.Offset;
		Pos.X += FMath::Sin(Time * 0.7f + F.Phase) * 35.0f;
		Pos.Y += FMath::Cos(Time * 0.5f + F.Phase) * 25.0f;
		SnowISM->UpdateInstanceTransform(i, FTransform(FRotator::ZeroRotator, Pos, FVector(F.Scale)), true, false, true);
	}
	SnowISM->MarkRenderStateDirty();
}

void AEllicArenaVisuals::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	FVector Center = EllicArenaConst::DefaultCenter();
	if (UWorld* World = GetWorld())
	{
		if (const AEllicArenaGameState* GS = World->GetGameState<AEllicArenaGameState>())
		{
			Center = GS->ArenaCenter;
		}
	}
	Center.Z = 0.0f;
	if (!bBuilt || !Center.Equals(BuiltCenter, 1.0f))
	{
		BuildArena(Center);
	}
	UpdateSnow(DeltaSeconds);
}

void AEllicArenaVisuals::SpawnBurst(const FVector& Location, const FLinearColor& Color, EEllicFxStyle Style)
{
	EllicArenaFX::SpawnBurst(GetWorld(), Location, Color, Style);
}

// ---------------------------------------------------------------------------
// AEllicServerBackdrop
// ---------------------------------------------------------------------------

AEllicServerBackdrop::AEllicServerBackdrop()
{
	PrimaryActorTick.bCanEverTick = false;
	bReplicates = false;

	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	RootComponent = Root;
}

void AEllicServerBackdrop::AddBox(const FVector& Center, const FVector& Size, const FLinearColor& Color)
{
	UStaticMeshComponent* Comp = NewObject<UStaticMeshComponent>(this);
	Comp->SetupAttachment(Root);
	Comp->SetStaticMesh(EllicArenaStyle::CubeMesh());
	Comp->SetRelativeLocation(Center);
	Comp->SetRelativeScale3D(Size / 100.0f);
	Comp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Comp->SetGenerateOverlapEvents(false);
	Comp->SetCastShadow(false);
	Comp->SetMobility(EComponentMobility::Movable);
	Comp->RegisterComponent();
	if (UMaterialInstanceDynamic* Mat = EllicArenaStyle::MakeColorMID(this, Color))
	{
		Comp->SetMaterial(0, Mat);
	}
	Parts.Add(Comp);
}

void AEllicServerBackdrop::BeginPlay()
{
	Super::BeginPlay();
	const FVector C = EllicArenaConst::DefaultCenter();
	const float R = 35000.0f;
	const float H = 9000.0f;
	// Unlit dark-blue room: floor, four walls and ceiling with slightly different shades for depth.
	AddBox(FVector(C.X, C.Y, -12.0f), FVector(R * 2.0f, R * 2.0f, 24.0f), FLinearColor(0.060f, 0.085f, 0.135f, 1.0f));
	AddBox(FVector(C.X + R, C.Y, H * 0.5f - 12.0f), FVector(24.0f, R * 2.0f, H), FLinearColor(0.032f, 0.052f, 0.095f, 1.0f));
	AddBox(FVector(C.X - R, C.Y, H * 0.5f - 12.0f), FVector(24.0f, R * 2.0f, H), FLinearColor(0.032f, 0.052f, 0.095f, 1.0f));
	AddBox(FVector(C.X, C.Y + R, H * 0.5f - 12.0f), FVector(R * 2.0f, 24.0f, H), FLinearColor(0.026f, 0.044f, 0.082f, 1.0f));
	AddBox(FVector(C.X, C.Y - R, H * 0.5f - 12.0f), FVector(R * 2.0f, 24.0f, H), FLinearColor(0.026f, 0.044f, 0.082f, 1.0f));
	AddBox(FVector(C.X, C.Y, H - 12.0f), FVector(R * 2.0f, R * 2.0f, 24.0f), FLinearColor(0.015f, 0.026f, 0.052f, 1.0f));
	// Floor grid lines so camera movement is easy to read.
	const FLinearColor Grid(0.10f, 0.16f, 0.25f, 1.0f);
	for (int32 i = -3; i <= 3; ++i)
	{
		const float Off = static_cast<float>(i) * 2000.0f;
		AddBox(FVector(C.X + Off, C.Y, 0.5f), FVector(12.0f, 14000.0f, 1.0f), Grid);
		AddBox(FVector(C.X, C.Y + Off, 0.5f), FVector(14000.0f, 12.0f, 1.0f), Grid);
	}
}

// ---------------------------------------------------------------------------
// AEllicTracerBeam
// ---------------------------------------------------------------------------

AEllicTracerBeam::AEllicTracerBeam()
{
	PrimaryActorTick.bCanEverTick = true;
	bReplicates = false;

	Root = CreateDefaultSubobject<USceneComponent>(TEXT("Root"));
	RootComponent = Root;

	Beam = CreateDefaultSubobject<UStaticMeshComponent>(TEXT("Beam"));
	Beam->SetupAttachment(Root);
	Beam->SetStaticMesh(EllicArenaStyle::CubeMesh());
	Beam->SetCollisionEnabled(ECollisionEnabled::NoCollision);
	Beam->SetGenerateOverlapEvents(false);
	Beam->SetCastShadow(false);
	Beam->SetMobility(EComponentMobility::Movable);
}

void AEllicTracerBeam::InitBeam(const FVector& Start, const FVector& End, const FLinearColor& Color)
{
	Age = 0.0f;
	const FVector Delta = End - Start;
	const float Len = Delta.Size();
	if (Len < 10.0f || !Beam)
	{
		Destroy();
		return;
	}
	Beam->SetWorldLocationAndRotation(Start + Delta * 0.5f, Delta.Rotation());
	BaseScale = FVector(Len / 100.0f, 0.035f, 0.035f);
	Beam->SetWorldScale3D(BaseScale);
	Beam->SetMaterial(0, EllicArenaStyle::MakeColorMID(this, Color));
}

void AEllicTracerBeam::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	Age += DeltaSeconds;
	if (Age >= 0.16f)
	{
		Destroy();
		return;
	}
	if (Beam)
	{
		const float T = 1.0f - FMath::Clamp(Age / 0.16f, 0.0f, 1.0f);
		Beam->SetWorldScale3D(FVector(BaseScale.X, BaseScale.Y * T, BaseScale.Z * T));
	}
}

namespace EllicArenaFX
{
	void SpawnBurst(UWorld* World, const FVector& Location, const FLinearColor& Color, EEllicFxStyle Style)
	{
		if (!World)
		{
			return;
		}
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		AEllicOneShotFX* FX = World->SpawnActor<AEllicOneShotFX>(AEllicOneShotFX::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, Params);
		if (FX)
		{
			FX->InitBurst(Location, Color, Style);
		}
	}

	void SpawnTracer(UWorld* World, const FVector& Start, const FVector& End, const FLinearColor& Color)
	{
		if (!World)
		{
			return;
		}
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		AEllicTracerBeam* Tracer = World->SpawnActor<AEllicTracerBeam>(AEllicTracerBeam::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, Params);
		if (Tracer)
		{
			Tracer->InitBeam(Start, End, Color);
		}
	}
}
