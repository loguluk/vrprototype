#include "EllicArenaGameState.h"
#include "EllicArenaActors.h"
#include "Net/UnrealNetwork.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Components/PrimitiveComponent.h"
#include "GameFramework/CharacterMovementComponent.h"

AEllicArenaGameState::AEllicArenaGameState()
{
	PrimaryActorTick.bCanEverTick = false;
	SlotLeftHandTransforms.Init(FTransform::Identity, 2);
	SlotHeadTransforms.Init(FTransform::Identity, 2);
}

void AEllicArenaGameState::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AEllicArenaGameState, Phase);
	DOREPLIFETIME(AEllicArenaGameState, RemainingTime);
	DOREPLIFETIME(AEllicArenaGameState, Score0);
	DOREPLIFETIME(AEllicArenaGameState, Score1);
	DOREPLIFETIME(AEllicArenaGameState, Side0);
	DOREPLIFETIME(AEllicArenaGameState, Side1);
	DOREPLIFETIME(AEllicArenaGameState, bSlot0Connected);
	DOREPLIFETIME(AEllicArenaGameState, bSlot1Connected);
	DOREPLIFETIME(AEllicArenaGameState, bBossMode);
	DOREPLIFETIME(AEllicArenaGameState, ArenaCenter);
	DOREPLIFETIME(AEllicArenaGameState, PopupSerial);
	DOREPLIFETIME(AEllicArenaGameState, PopupSlot);
	DOREPLIFETIME(AEllicArenaGameState, PopupPoints);
	DOREPLIFETIME(AEllicArenaGameState, SlotLeftHandTransforms);
	DOREPLIFETIME(AEllicArenaGameState, SlotHeadTransforms);
}

void AEllicArenaGameState::BeginPlay()
{
	Super::BeginPlay();

	// The legacy VRPawn blueprint looks up a Creeper actor every tick for its old debug/HUD logic.
	// We keep one inert legacy placeholder in the level (so the blueprint never indexes an empty array)
	// and make sure it is invisible, immobile and harmless; the real wandering mobs are AEllicWanderer.
	if (UWorld* World = GetWorld())
	{
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			AActor* A = *It;
			if (!A)
			{
				continue;
			}
			const FString ClassName = A->GetClass()->GetName();
			if (ClassName.Equals(TEXT("ai_C")))
			{
				A->SetActorTickEnabled(false);
				A->SetActorHiddenInGame(true);
				A->SetActorEnableCollision(false);
				A->SetCanBeDamaged(false);
				A->SetActorLocation(FVector(1000.0f, 0.0f, 88.0f));
				if (UCharacterMovementComponent* Move = A->FindComponentByClass<UCharacterMovementComponent>())
				{
					Move->DisableMovement();
					Move->SetComponentTickEnabled(false);
				}
				TArray<UPrimitiveComponent*> Prims;
				A->GetComponents<UPrimitiveComponent>(Prims);
				for (UPrimitiveComponent* P : Prims)
				{
					if (P)
					{
						P->SetCollisionEnabled(ECollisionEnabled::NoCollision);
						P->SetGenerateOverlapEvents(false);
					}
				}
			}
			else if (ClassName.Equals(TEXT("AIController")))
			{
				A->SetActorTickEnabled(false);
			}
		}
	}

	// Clients need passthrough (video see-through). On Windows the server simply uses its status UI.
#if PLATFORM_ANDROID
	if (GetNetMode() == NM_Client)
	{
		// PICO video see-through: use camera image as background.
		// UPICOXRHMDFunctionLibrary::PXR_SetSeeThroughBackground(true) is called from the player controller.
	}
#endif
	EnsureLocalVisuals();
}

void AEllicArenaGameState::EnsureLocalVisuals()
{
	if (GetNetMode() == NM_DedicatedServer || LocalVisuals)
	{
		return;
	}
	if (UWorld* World = GetWorld())
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		LocalVisuals = World->SpawnActor<AEllicArenaVisuals>(AEllicArenaVisuals::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, Params);
		if (GetNetMode() == NM_Client && !LocalBackdrop)
		{
			// ?? ???????-??????????? ?????? ??? ?????? AEllicServerBackdrop; ???????-????? ?? ???? ?????,
			// ????? ???? ????? ?????? ?????? ??? ????? ??? ???? ? ????.
			LocalBackdrop = World->SpawnActor<AEllicServerBackdrop>(AEllicServerBackdrop::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, Params);
		}
		UE_LOG(LogTemp, Log, TEXT("EllicArena: local visuals ensured (netmode=%d visuals=%d backdrop=%d)"),
			static_cast<int32>(GetNetMode()), LocalVisuals ? 1 : 0, LocalBackdrop ? 1 : 0);
	}
}

bool AEllicArenaGameState::IsSideTaken(EEllicSide Side, int32 ExceptSlot) const
{
	if (Side == EEllicSide::None)
	{
		return false;
	}
	if (ExceptSlot != 0 && Side0 == Side)
	{
		return true;
	}
	if (ExceptSlot != 1 && Side1 == Side)
	{
		return true;
	}
	return false;
}

FVector AEllicArenaGameState::GetSpawnLocation(int32 Slot) const
{
	// Both players always spawn at the single calibrated arena center point.
	FVector Loc = ArenaCenter;
	Loc.Z = 0.0f;
	return Loc;
}

FRotator AEllicArenaGameState::GetSpawnRotation(int32 Slot) const
{
	// Both players face the same direction from the shared spawn point.
	return FRotator(0.0f, 0.0f, 0.0f);
}

void AEllicArenaGameState::MulticastBurst_Implementation(FVector Location, FLinearColor Color, uint8 Style)
{
	if (UWorld* World = GetWorld())
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		AEllicOneShotFX* FX = World->SpawnActor<AEllicOneShotFX>(AEllicOneShotFX::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, Params);
		if (FX)
		{
			FX->InitBurst(Location, Color, static_cast<EEllicFxStyle>(Style));
		}
	}
}

void AEllicArenaGameState::MulticastTracer_Implementation(FVector Start, FVector End, FLinearColor Color)
{
	EllicArenaFX::SpawnTracer(GetWorld(), Start, End, Color);
}
