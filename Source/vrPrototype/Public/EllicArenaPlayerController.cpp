#include "EllicArenaPlayerController.h"
#include "EllicArenaGameState.h"
#include "EllicArenaGameMode.h"
#include "EllicArenaWidgets.h"
#include "EllicArenaActors.h"
#include "EllicArenaStyle.h"
#include "EllicBossVisuals.h"
#include "EllicHeadsetJoinSubsystem.h"
#include "GameFramework/PlayerState.h"
#include "EllicBossWidgets.h"
#include "Components/WidgetComponent.h"
#include "Components/WidgetInteractionComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Camera/CameraComponent.h"
#include "MotionControllerComponent.h"
#include "GameFramework/Pawn.h"
#include "Engine/World.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "Engine/GameViewportClient.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Net/UnrealNetwork.h"
#include "UObject/UnrealType.h"
#include "HAL/PlatformProcess.h"
#include "Misc/CoreDelegates.h"
#include "EllicBossGameMode.h"
#include "Interfaces/OnlineSessionInterface.h"
#include "Online/OnlineSessionNames.h"
#include "OnlineSubsystem.h"
#include "Kismet/GameplayStatics.h"

#if PLATFORM_ANDROID
#include "PXR_HMDFunctionLibrary.h"
#include "PXR_Plugin_Types.h"
#endif

// Масштаб старого робота-аватара: в Boss-режиме ELLIC меньше (1.4 м * 0.72 ≈ 1.0 м).
static float GBossRobotHeightScale = 1.0f;

void AEllicArenaPlayerController::SetBossRobotScale(float InScale)
{
	GBossRobotHeightScale = FMath::Clamp(InScale, 0.3f, 2.0f);
}

AEllicArenaPlayerController::AEllicArenaPlayerController()
{
	PrimaryActorTick.bCanEverTick = true;
	bShowMouseCursor = false;
	bReplicates = true;
}

void AEllicArenaPlayerController::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
	Super::GetLifetimeReplicatedProps(OutLifetimeProps);
	DOREPLIFETIME(AEllicArenaPlayerController, ArenaSlot);
	DOREPLIFETIME(AEllicArenaPlayerController, bHeadsetReady);
}

bool AEllicArenaPlayerController::IsServerHostController() const
{
	if (bBossPilotLocal)
	{
		return false;
	}
	return GetNetMode() != NM_Client && GetNetConnection() == nullptr;
}

void AEllicArenaPlayerController::BeginPlay()
{
	Super::BeginPlay();

	if (IsServerHostController())
	{
		// The PC server screen has clickable control buttons on the right; show the mouse cursor.
		bShowMouseCursor = true;
		FInputModeGameAndUI InputMode;
		SetInputMode(InputMode);
	}
	if (IsLocalController() && !IsServerHostController())
	{
		FParse::Value(FCommandLine::Get(), TEXT("EllicAutoSide="), AutoSide);
		bAutoFireTest = FParse::Param(FCommandLine::Get(), TEXT("EllicAutoFireTest"));
		bFakeCabinTest = FParse::Param(FCommandLine::Get(), TEXT("EllicFakeCabin"));
		FParse::Value(FCommandLine::Get(), TEXT("EllicFakePitch="), FakeCabinPitch);
		bAutoRealShoot = FParse::Param(FCommandLine::Get(), TEXT("EllicAutoRealShoot"));
		bAutoWalkTest = FParse::Param(FCommandLine::Get(), TEXT("EllicAutoWalkTest"));
		double CX = 0.0, CY = 0.0;
		if (FParse::Value(FCommandLine::Get(), TEXT("EllicAutoCenterX="), CX) && FParse::Value(FCommandLine::Get(), TEXT("EllicAutoCenterY="), CY))
		{
			bAutoCenterSet = true;
			AutoCenterX = static_cast<float>(CX);
			AutoCenterY = static_cast<float>(CY);
		}
		if (!AutoSide.IsEmpty())
		{
			UE_LOG(LogTemp, Log, TEXT("EllicArena: auto-test client side=%s center=(%d,%.0f,%.0f)"), *AutoSide, bAutoCenterSet ? 1 : 0, AutoCenterX, AutoCenterY);
		}
	}
#if PLATFORM_ANDROID
	if (IsLocalController())
	{
		ForegroundDelegateHandle = FCoreDelegates::ApplicationHasEnteredForegroundDelegate.AddUObject(this, &AEllicArenaPlayerController::HandleAppEnteredForeground);
	}
#endif
}

void AEllicArenaPlayerController::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
#if PLATFORM_ANDROID
	if (ForegroundDelegateHandle.IsValid())
	{
		FCoreDelegates::ApplicationHasEnteredForegroundDelegate.Remove(ForegroundDelegateHandle);
		ForegroundDelegateHandle.Reset();
	}
#endif
	Super::EndPlay(EndPlayReason);
}

void AEllicArenaPlayerController::HandleAppEnteredForeground()
{
	bPassthroughRequested = false;
	PassthroughCheckTimer = 0.0f;
	UE_LOG(LogTemp, Display, TEXT("EllicArena: app entered foreground, re-applying PICO see-through"));
}

void AEllicArenaPlayerController::UpdatePassthrough(float DeltaSeconds)
{
#if PLATFORM_ANDROID
	if (GetNetMode() != NM_Client)
	{
		return;
	}
	PassthroughCheckTimer -= DeltaSeconds;
	if (PassthroughCheckTimer > 0.0f)
	{
		return;
	}
	// PICO drops see-through when the app is paused (headset off/sleep). Re-apply on resume,
	// retry quickly on failure, and re-assert periodically while running.
	PassthroughCheckTimer = bPassthroughRequested ? 2.0f : 0.25f;
	const int32 R = UPICOXRHMDFunctionLibrary::PXR_SetSeeThroughBackground(true);
	if (R == 0)
	{
		if (!bPassthroughRequested)
		{
			UE_LOG(LogTemp, Display, TEXT("EllicArena: PICO see-through background enabled"));
		}
		bPassthroughRequested = true;
		bLoggedPassthroughFailure = false;
	}
	else
	{
		if (bPassthroughRequested || !bLoggedPassthroughFailure)
		{
			UE_LOG(LogTemp, Warning, TEXT("EllicArena: PICO see-through background failed (ret=%d), will retry"), R);
			bLoggedPassthroughFailure = true;
		}
		bPassthroughRequested = false;
	}
#endif
}

USceneComponent* AEllicArenaPlayerController::FindPawnComponent(APawn* InPawn, const TCHAR* NamePart) const
{
	if (!InPawn)
	{
		return nullptr;
	}
	const FString Needle(NamePart);
	for (UActorComponent* Comp : InPawn->GetComponents())
	{
		USceneComponent* Scene = Cast<USceneComponent>(Comp);
		if (Scene && Scene->GetName().Contains(Needle))
		{
			return Scene;
		}
	}
	return nullptr;
}

USceneComponent* AEllicArenaPlayerController::FindPawnComponentExact(APawn* InPawn, const TCHAR* ExactName) const
{
	if (!InPawn)
	{
		return nullptr;
	}
	const FString Needle(ExactName);
	for (UActorComponent* Comp : InPawn->GetComponents())
	{
		if (Comp && Comp->GetName().Equals(Needle, ESearchCase::IgnoreCase))
		{
			return Cast<USceneComponent>(Comp);
		}
	}
	return nullptr;
}

USceneComponent* AEllicArenaPlayerController::FindClientLeftAimSource(APawn* InPawn) const
{
	// Aim pose points where the controller points; never use the hand mesh forward vector here
	// (its relative rotation is (-25,-180,90) and its forward axis does not match the aim ray).
	if (USceneComponent* Aim = FindPawnComponentExact(InPawn, TEXT("MotionControllerLeftAim")))
	{
		return Aim;
	}
	if (USceneComponent* Grip = FindPawnComponentExact(InPawn, TEXT("MotionControllerLeftGrip")))
	{
		return Grip;
	}
	return FindPawnComponent(InPawn, TEXT("Camera"));
}

USceneComponent* AEllicArenaPlayerController::FindClientLeftHandPositionSource(APawn* InPawn) const
{
	// HandLeft is the tracked left-hand mesh attached to MotionControllerLeftGrip. The VRPawn
	// blueprint replicates its world transform to the server and drives HandLeft_Rep there.
	// Its position therefore matches the server's replicated HandLeft_Rep used for calibration.
	if (USceneComponent* Hand = FindPawnComponentExact(InPawn, TEXT("HandLeft")))
	{
		return Hand;
	}
	return FindClientLeftAimSource(InPawn);
}

USceneComponent* AEllicArenaPlayerController::FindClientGunSource(APawn* InPawn) const
{
	// The VRPawn blueprint uses the world transform of its "Audio" component as the shot
	// (muzzle/gun) transform. Use the same component so the laser sight and C++ shots match the gun.
	if (USceneComponent* AudioComp = FindPawnComponentExact(InPawn, TEXT("Audio")))
	{
		return AudioComp;
	}
	if (USceneComponent* HandR = FindPawnComponentExact(InPawn, TEXT("HandRight")))
	{
		return HandR;
	}
	if (USceneComponent* AimR = FindPawnComponentExact(InPawn, TEXT("MotionControllerRightAim")))
	{
		return AimR;
	}
	if (USceneComponent* GripR = FindPawnComponentExact(InPawn, TEXT("MotionControllerRightGrip")))
	{
		return GripR;
	}
	return FindClientLeftAimSource(InPawn);
}

bool AEllicArenaPlayerController::IsAnyTriggerDown(const TArray<FKey>& Keys) const
{
	for (const FKey& Key : Keys)
	{
		if (IsInputKeyDown(Key))
		{
			return true;
		}
	}
	return false;
}

bool AEllicArenaPlayerController::IsLeftTriggerDown() const
{
	// The right controller is strapped to the ELLIC frame, so every action (UI click, calibration)
	// uses the left controller trigger. Check both the click key and the analog trigger axis:
	// some PICO runtimes report the click key only briefly, while the axis stays reliable.
	static const TArray<FKey> ClickKeys = {
		FKey(FName(TEXT("PICOTouch_Left_Trigger_Click"))),
		FKey(FName(TEXT("PICOTouch_Left_Grip_Click"))),
		FKey(FName(TEXT("OculusTouch_Left_Trigger_Click"))),
		FKey(FName(TEXT("Vive_Left_Trigger_Click"))),
		FKey(FName(TEXT("ValveIndex_Left_Trigger_Click"))),
		FKey(FName(TEXT("MixedReality_Left_Trigger_Click")))
	};
	if (IsAnyTriggerDown(ClickKeys))
	{
		return true;
	}
	static const TArray<FKey> AxisKeys = {
		FKey(FName(TEXT("PICOTouch_Left_Trigger_Axis"))),
		FKey(FName(TEXT("PICOTouch_Left_Grip_Axis"))),
		FKey(FName(TEXT("OculusTouch_Left_Trigger_Axis"))),
		FKey(FName(TEXT("Vive_Left_Trigger_Axis"))),
		FKey(FName(TEXT("ValveIndex_Left_Trigger_Axis"))),
		FKey(FName(TEXT("MixedReality_Left_Trigger_Axis")))
	};
	for (const FKey& Key : AxisKeys)
	{
		if (GetInputAnalogKeyState(Key) > 0.35f)
		{
			return true;
		}
	}
#if PLATFORM_ANDROID
	// Direct PICO SDK fallback: on some PICO OS builds triggerclickValue is not emitted through
	// the Unreal key state, while the raw controller input state always carries triggerValue.
	static int32 (*PxrGetControllerInputStateFn)(uint32_t, PxrControllerInputState*) = nullptr;
	static bool bPicoResolveLogged = false;
	static void* PxrHandle = nullptr;
	if (!PxrGetControllerInputStateFn)
	{
		if (!PxrHandle)
		{
			PxrHandle = FPlatformProcess::GetDllHandle(TEXT("libpxr_api.so"));
		}
		if (PxrHandle)
		{
			PxrGetControllerInputStateFn = reinterpret_cast<int32(*)(uint32_t, PxrControllerInputState*)>(
				FPlatformProcess::GetDllExport(PxrHandle, TEXT("Pxr_GetControllerInputState")));
		}
		if (!bPicoResolveLogged && PxrGetControllerInputStateFn)
		{
			bPicoResolveLogged = true;
			UE_LOG(LogTemp, Log, TEXT("EllicArena: PICO raw trigger polling ready"));
		}
	}
	if (PxrGetControllerInputStateFn)
	{
		PxrControllerInputState State = {};
		// 0 = PICO left controller. Grip is accepted as an alternate button in VR menus.
		if (PxrGetControllerInputStateFn(0, &State) == 0
			&& (State.triggerclickValue != 0 || State.triggerValue > 0.35f || State.gripValue > 0.5f))
		{
			return true;
		}
	}
#endif
	return false;
}

int32 AEllicArenaPlayerController::ReadLocalAmmo(const APawn* InPawn) const
{
	if (!InPawn)
	{
		return 0;
	}
	if (FIntProperty* Prop = FindFProperty<FIntProperty>(InPawn->GetClass(), FName(TEXT("AMMO"))))
	{
		return Prop->GetPropertyValue_InContainer(InPawn);
	}
	return 0;
}

void AEllicArenaPlayerController::SetLocalAmmo(APawn* InPawn, int32 NewAmmo) const
{
	if (!InPawn)
	{
		return;
	}
	if (FIntProperty* Prop = FindFProperty<FIntProperty>(InPawn->GetClass(), FName(TEXT("AMMO"))))
	{
		Prop->SetPropertyValue_InContainer(InPawn, NewAmmo);
	}
}

void AEllicArenaPlayerController::ConfigureVRPawnAvatar(APawn* Pawn, bool bLocalOwner)
{
	if (!Pawn)
	{
		return;
	}
	if (Pawn->HasAuthority() && !Pawn->GetIsReplicated())
	{
		Pawn->SetReplicates(true);
	}
	// The legacy VRPawn blueprint tick has a broken relative/world interpolation for its
	// replicated hands/robot (Head_Rep drifts far away from the player). Keep its tick only on
	// the owning client (hand animation/input); on the server and remote proxies we drive the
	// replicated visuals ourselves from the pose RPC/GameState.
	if (!bLocalOwner)
	{
		Pawn->SetActorTickEnabled(false);
	}
	for (UActorComponent* Comp : Pawn->GetComponents())
	{
		UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Comp);
		if (!Mesh)
		{
			continue;
		}
		const FString CompName = Mesh->GetName();
		const UStaticMesh* StaticMesh = Mesh->GetStaticMesh();
		const bool bIsRobot = CompName.Equals(TEXT("Head_Rep"))
			|| (StaticMesh && StaticMesh->GetPathName().Contains(TEXT("kaino_mech")));
		if (bIsRobot)
		{
			// Head_Rep carries the big mech mesh in VRPawn. It is the remote avatar/robot:
			// visible to the server spectator and to the other player, hidden from its owner.
			Mesh->SetVisibility(!bLocalOwner, true);
			Mesh->SetHiddenInGame(bLocalOwner);
			Mesh->SetOwnerNoSee(false);
			Mesh->SetOnlyOwnerSee(false);
			Mesh->SetCastShadow(false);
			if (Pawn->HasAuthority())
			{
				Mesh->SetIsReplicated(true);
			}
		}
		else if (CompName.Equals(TEXT("HandLeft_Rep")))
		{
			Mesh->SetVisibility(!bLocalOwner, true);
			Mesh->SetHiddenInGame(bLocalOwner);
			Mesh->SetOwnerNoSee(false);
		}
		else if (CompName.Equals(TEXT("HandRight_Rep")))
		{
			// Right controller is strapped to ELLIC and not replicated by us.
			Mesh->SetVisibility(false, true);
			Mesh->SetHiddenInGame(true);
		}
	}
}

FTransform AEllicArenaPlayerController::MakeRobotTransform(const FVector& HeadLocation, const FRotator& HeadRotation)
{
	// Robot avatar: horizontal translation follows the player on XY; height (Z) is pinned to
	// one level (the floor) in ApplyVRPawnAvatarPose. Rotation is yaw-only around Z
	// (pitch/roll from the headset are ignored so the robot stays upright).
	// The exact scale is computed from the mesh bounds in ApplyVRPawnAvatarPose so the robot
	// stands exactly 1.4 m tall.
	return FTransform(FRotator(0.0f, HeadRotation.Yaw - 90.0f, 0.0f),
		HeadLocation, FVector(1.0f));
}

void AEllicArenaPlayerController::ApplyVRPawnAvatarPose(APawn* Pawn, bool bLocalOwner, const FTransform& LeftHandTransform, const FTransform& RobotTransform, bool bHasPose)
{
	if (!Pawn)
	{
		return;
	}
	for (UActorComponent* Comp : Pawn->GetComponents())
	{
		UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Comp);
		if (!Mesh)
		{
			continue;
		}
		const FString CompName = Mesh->GetName();
		const UStaticMesh* StaticMesh = Mesh->GetStaticMesh();
		const bool bIsRobot = CompName.Equals(TEXT("Head_Rep"))
			|| (StaticMesh && StaticMesh->GetPathName().Contains(TEXT("kaino_mech")));
		if (bIsRobot)
		{
			Mesh->SetVisibility(!bLocalOwner, true);
			Mesh->SetHiddenInGame(bLocalOwner);
			Mesh->SetOwnerNoSee(false);
			if (!bLocalOwner && bHasPose)
			{
				const float DesiredRobotHeight = 140.0f * GBossRobotHeightScale; // 1.4 м обычно, ~1.0 м в Boss-режиме
				float RobotScaleZ = 0.218f;
				float FloorOffsetZ = 0.0f;
				if (StaticMesh)
				{
					const FBoxSphereBounds LocalBounds = StaticMesh->GetBounds();
					const float NativeHeight = FMath::Max(LocalBounds.BoxExtent.Z * 2.0f, 1.0f);
					RobotScaleZ = DesiredRobotHeight / NativeHeight;
					FloorOffsetZ = (LocalBounds.Origin.Z - LocalBounds.BoxExtent.Z) * RobotScaleZ;
				}
				const FVector RobotScale(RobotScaleZ);
				// Only XY follows the player; Z stays at one fixed level (feet on the pawn's floor
				// plane) regardless of headset height/crouching.
				const FVector RobotHead = RobotTransform.GetLocation();
				const FVector Loc(RobotHead.X, RobotHead.Y, Pawn->GetActorLocation().Z - FloorOffsetZ);
				const float YawOnly = RobotTransform.Rotator().Yaw;
				Mesh->SetWorldLocationAndRotation(Loc, FRotator(0.0f, YawOnly, 0.0f), false, nullptr, ETeleportType::TeleportPhysics);
				Mesh->SetWorldScale3D(RobotScale);
			}
		}
		else if (CompName.Equals(TEXT("HandLeft_Rep")))
		{
			Mesh->SetVisibility(!bLocalOwner, true);
			Mesh->SetHiddenInGame(bLocalOwner);
			if (!bLocalOwner && bHasPose)
			{
				Mesh->SetWorldLocationAndRotation(LeftHandTransform.GetLocation(), LeftHandTransform.Rotator(), false, nullptr, ETeleportType::TeleportPhysics);
			}
		}
		else if (CompName.Equals(TEXT("HandRight_Rep")))
		{
			Mesh->SetVisibility(false, true);
			Mesh->SetHiddenInGame(true);
		}
	}
}

bool AEllicArenaPlayerController::GetServerLeftPose(FVector& OutHandLocation, FVector& OutAimDirection) const
{
	if (!bHasServerLeftPose)
	{
		return false;
	}
	OutHandLocation = ServerLeftHandLocation;
	OutAimDirection = ServerLeftAimDirection;
	return true;
}

bool AEllicArenaPlayerController::GetServerHeadPose(FVector& OutHeadLocation, FRotator& OutHeadRotation) const
{
	if (!bHasServerHeadPose || FPlatformTime::Seconds() - LastServerHeadPoseAt > 2.0)
	{
		return false;
	}
	OutHeadLocation = ServerHeadLocation;
	OutHeadRotation = ServerHeadRotation;
	return true;
}

void AEllicArenaPlayerController::DisableOldVrUi(APawn* InPawn)
{
	if (bOldUiDisabled || !InPawn)
	{
		return;
	}
	bOldUiDisabled = true;
	for (UActorComponent* Comp : InPawn->GetComponents())
	{
		if (UWidgetInteractionComponent* OldInteraction = Cast<UWidgetInteractionComponent>(Comp))
		{
			OldInteraction->Deactivate();
		}
		if (UWidgetComponent* OldWidget = Cast<UWidgetComponent>(Comp))
		{
			OldVrWidgetComp = OldWidget;
			OldWidget->SetVisibility(false, true);
			OldWidget->SetHiddenInGame(true);
			OldWidget->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			OldWidget->SetCollisionResponseToAllChannels(ECR_Ignore);
			OldWidget->SetGenerateOverlapEvents(false);
			OldWidget->Deactivate();
		}
	}
}

void AEllicArenaPlayerController::EnsureLocalUi()
{
	if (bLocalUiInitialized)
	{
		return;
	}
	APawn* P = GetPawn();
	if (!P)
	{
		return;
	}

	USceneComponent* CameraComp = FindPawnComponent(P, TEXT("Camera"));
	if (!CameraComp)
	{
		CameraComp = Cast<USceneComponent>(P->GetRootComponent());
	}
	if (!CameraComp)
	{
		return;
	}

	DisableOldVrUi(P);

	HudWidget = CreateWidget<UEllicArenaHudWidget>(this, UEllicArenaHudWidget::StaticClass());
	MenuWidget = CreateWidget<UEllicArenaMenuWidget>(this, UEllicArenaMenuWidget::StaticClass());

	if (HudWidget)
	{
		HudWidgetComp = NewObject<UWidgetComponent>(P, TEXT("EllicHudComp"));
		HudWidgetComp->SetupAttachment(CameraComp);
		HudWidgetComp->RegisterComponent();
		HudWidgetComp->SetWidgetSpace(EWidgetSpace::World);
		HudWidgetComp->SetDrawSize(FVector2D(900.0f, 160.0f));
		HudWidgetComp->SetBlendMode(EWidgetBlendMode::Transparent);
		HudWidgetComp->SetBackgroundColor(FLinearColor(0.0f, 0.0f, 0.0f, 0.0f));
		HudWidgetComp->SetTwoSided(true);
		HudWidgetComp->SetRelativeLocationAndRotation(FVector(150.0f, 0.0f, -27.0f), FRotator(0.0f, 180.0f, 0.0f));
		HudWidgetComp->SetRelativeScale3D(FVector(0.15f));
		HudWidgetComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		HudWidgetComp->SetCastShadow(false);
		HudWidgetComp->SetWidget(HudWidget);
		HudWidgetComp->SetVisibility(true, true);
	}

	if (MenuWidget)
	{
		MenuWidgetComp = NewObject<UWidgetComponent>(P, TEXT("EllicMenuComp"));
		MenuWidgetComp->SetupAttachment(CameraComp);
		MenuWidgetComp->RegisterComponent();
		MenuWidgetComp->SetWidgetSpace(EWidgetSpace::World);
		MenuWidgetComp->SetDrawSize(FVector2D(900.0f, 640.0f));
		MenuWidgetComp->SetBlendMode(EWidgetBlendMode::Transparent);
		MenuWidgetComp->SetBackgroundColor(FLinearColor(0.0f, 0.0f, 0.0f, 0.0f));
		MenuWidgetComp->SetTwoSided(true);
		MenuWidgetComp->SetRelativeLocationAndRotation(FVector(170.0f, 0.0f, -6.0f), FRotator(0.0f, 180.0f, 0.0f));
		MenuWidgetComp->SetRelativeScale3D(FVector(0.17f));
		MenuWidgetComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		MenuWidgetComp->SetCollisionObjectType(ECC_WorldDynamic);
		MenuWidgetComp->SetCollisionResponseToAllChannels(ECR_Ignore);
		MenuWidgetComp->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
		MenuWidgetComp->SetCastShadow(false);
		MenuWidgetComp->SetWidget(MenuWidget);
		MenuWidgetComp->SetVisibility(false, true);
	}

	USceneComponent* LeftAim = FindClientLeftAimSource(P);
	if (!LeftAim)
	{
		LeftAim = CameraComp;
	}

	// Right controller is fixed on the ELLIC frame; all UI interaction comes from the left controller.
	// We do our own analytic ray-vs-menu-plane test and direct button hit-testing below, so
	// WidgetInteractionComponent (and its Slate pointer/focus quirks) is not needed.
	InteractionComp = nullptr;

	RayMatGood = EllicArenaStyle::MakeColorMID(this, FLinearColor(1.0f, 0.82f, 0.22f, 1.0f));
	RayMatBad = EllicArenaStyle::MakeColorMID(this, FLinearColor(1.0f, 0.12f, 0.10f, 1.0f));

	auto MakeRay = [this, P](const TCHAR* Name, USceneComponent* Parent) -> UStaticMeshComponent*
	{
		UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(P, Name);
		C->SetupAttachment(Parent);
		C->SetStaticMesh(EllicArenaStyle::CubeMesh());
		C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		C->SetGenerateOverlapEvents(false);
		C->SetCastShadow(false);
		C->RegisterComponent();
		C->SetVisibility(false);
		return C;
	};
	LeftRayMesh = MakeRay(TEXT("EllicLeftRay"), LeftAim);
	if (LeftRayMesh && RayMatGood)
	{
		LeftRayMesh->SetMaterial(0, RayMatGood);
	}

	// Red laser sight on the gun during the match (local to this player).
	LaserSightMat = EllicArenaStyle::MakeColorMID(this, FLinearColor(1.0f, 0.06f, 0.04f, 1.0f));
	LaserSightMesh = MakeRay(TEXT("EllicLaserSight"), LeftAim);
	if (LaserSightMesh)
	{
		if (LaserSightMat)
		{
			LaserSightMesh->SetMaterial(0, LaserSightMat);
		}
		LaserSightMesh->SetVisibility(false);
	}

	// Lobby: do not let the old VR pawn fire or teleport until the match is running.
	P->DisableInput(this);
	bPawnInputInitialized = true;
	bPawnInputEnabled = false;

	bLocalUiInitialized = true;
	UE_LOG(LogTemp, Log, TEXT("EllicArena: local UI created on client slot=%d pawn=%s camera=%s aimSource=%s hud=%d menu=%d"),
		ArenaSlot, *P->GetClass()->GetName(), *CameraComp->GetName(), *LeftAim->GetName(),
		HudWidgetComp ? 1 : 0, MenuWidgetComp ? 1 : 0);
}

void AEllicArenaPlayerController::UpdateRay(UStaticMeshComponent* Ray, const FVector& Start, const FVector& End, float Thickness)
{
	if (!Ray)
	{
		return;
	}
	const FVector Delta = End - Start;
	const float Len = Delta.Size();
	if (Len < 2.0f)
	{
		Ray->SetVisibility(false);
		return;
	}
	Ray->SetWorldLocationAndRotation(Start + Delta * 0.5f, Delta.Rotation());
	Ray->SetWorldScale3D(FVector(Len / 100.0f, Thickness / 100.0f, Thickness / 100.0f));
	Ray->SetVisibility(true);
}

void AEllicArenaPlayerController::UpdateLocalCabin(APawn* P)
{
	if (!P)
	{
		return;
	}
	if (bFakeCabinTest)
	{
		// Desktop test without a headset: put the VRPawn camera at eye height like in the HMD.
		if (USceneComponent* FakeCam = FindPawnComponent(P, TEXT("Camera")))
		{
			FakeCam->SetWorldLocation(P->GetActorLocation() + FVector(0.0f, 0.0f, 170.0f), false, nullptr, ETeleportType::TeleportPhysics);
			if (FMath::Abs(FakeCabinPitch) > 0.01f)
			{
				// Test only: pitch the fake HMD camera (negative = look down) to inspect the lowered cabin.
				FakeCam->SetWorldRotation(FRotator(FakeCabinPitch, FakeCam->GetComponentRotation().Yaw, 0.0f), false, nullptr, ETeleportType::TeleportPhysics);
			}
		}
	}
	// The cockpit HUD screen centre sits at this local Z inside the cabin; anchoring uses it
	// to place the cabin window a chosen distance below the pilot's eyes.
	const float HudScreenLocalZ = -20.5f;
	if (!bCabinCreated)
	{
		USceneComponent* CameraComp = FindPawnComponent(P, TEXT("Camera"));
		USceneComponent* GunComp = FindClientGunSource(P);
		if (!CameraComp || !GunComp)
		{
			return;
		}
		FVector EyeLoc = CameraComp->GetComponentLocation();
		FVector GunLoc = GunComp->GetComponentLocation();
		// Wait until both the headset eye pose and the gun are tracked (not at the floor origin).
		if (EyeLoc.Z < P->GetActorLocation().Z + 40.0f || GunLoc.Z < P->GetActorLocation().Z + 10.0f)
		{
			if (!bFakeCabinTest)
			{
				return;
			}
			EyeLoc = P->GetActorLocation() + FVector(0.0f, 0.0f, 170.0f);
			GunLoc = EyeLoc + FVector(0.0f, 10.0f, -22.0f);
		}
		CabinMatFrame = EllicArenaStyle::MakeColorMID(this, FLinearColor(0.10f, 0.15f, 0.24f, 1.0f));
		CabinMatPanel = EllicArenaStyle::MakeColorMID(this, FLinearColor(0.025f, 0.04f, 0.065f, 1.0f));
		CabinMatCyan = EllicArenaStyle::MakeColorMID(this, FLinearColor(0.05f, 0.75f, 1.0f, 1.0f));
		CabinMatGreen = EllicArenaStyle::MakeColorMID(this, FLinearColor(0.10f, 0.95f, 0.35f, 1.0f));
		CabinMatAmber = EllicArenaStyle::MakeColorMID(this, FLinearColor(1.0f, 0.62f, 0.05f, 1.0f));
		UMaterialInstanceDynamic* MatAccent = EllicArenaStyle::MakeColorMID(this, FLinearColor(0.95f, 0.48f, 0.08f, 1.0f));
		UMaterialInstanceDynamic* MatRed = EllicArenaStyle::MakeColorMID(this, FLinearColor(1.0f, 0.10f, 0.08f, 1.0f));

		const float HX = 70.0f;
		const float HY = 85.0f;
		const float TopZ = 67.0f;
		const float BotZ = -67.0f;
		UMaterialInstanceDynamic* MatSteel = EllicArenaStyle::MakeColorMID(this, FLinearColor(0.22f, 0.30f, 0.44f, 1.0f));
		UMaterialInstanceDynamic* MatLight = EllicArenaStyle::MakeColorMID(this, FLinearColor(0.65f, 0.82f, 1.0f, 1.0f));
		UMaterialInstanceDynamic* MatDimCyan = EllicArenaStyle::MakeColorMID(this, FLinearColor(0.03f, 0.16f, 0.24f, 1.0f));
		UMaterialInstanceDynamic* MatDark = EllicArenaStyle::MakeColorMID(this, FLinearColor(0.015f, 0.025f, 0.045f, 1.0f));

		CabinRoot = NewObject<USceneComponent>(P, TEXT("EllicCabinRoot"));
		CabinRoot->SetupAttachment(P->GetRootComponent());
		CabinRoot->RegisterComponent();
		CabinParts.Reset();

		auto AddMesh = [this, P](UStaticMesh* Mesh, const FVector& Loc, const FRotator& Rot, const FVector& SizeCm, UMaterialInstanceDynamic* Mat) -> UStaticMeshComponent*
		{
			UStaticMeshComponent* C = NewObject<UStaticMeshComponent>(P);
			C->SetupAttachment(CabinRoot);
			C->SetStaticMesh(Mesh);
			C->SetRelativeLocation(Loc);
			C->SetRelativeRotation(Rot);
			C->SetRelativeScale3D(SizeCm / 100.0f);
			C->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			C->SetGenerateOverlapEvents(false);
			C->SetCastShadow(false);
			C->SetMobility(EComponentMobility::Movable);
			C->RegisterComponent();
			if (Mat)
			{
				C->SetMaterial(0, Mat);
			}
			CabinParts.Add(C);
			return C;
		};
		auto AddBox = [this, &AddMesh](const FVector& Loc, const FVector& SizeCm, UMaterialInstanceDynamic* Mat) -> UStaticMeshComponent*
		{
			return AddMesh(EllicArenaStyle::CubeMesh(), Loc, FRotator::ZeroRotator, SizeCm, Mat);
		};
		auto AddCyl = [this, &AddMesh](const FVector& Loc, const FRotator& Rot, const FVector& SizeCm, UMaterialInstanceDynamic* Mat) -> UStaticMeshComponent*
		{
			return AddMesh(EllicArenaStyle::CylinderMesh(), Loc, Rot, SizeCm, Mat);
		};
		auto AddSphere = [this, &AddMesh](const FVector& Loc, const FVector& SizeCm, UMaterialInstanceDynamic* Mat) -> UStaticMeshComponent*
		{
			return AddMesh(EllicArenaStyle::SphereMesh(), Loc, FRotator::ZeroRotator, SizeCm, Mat);
		};

		// ?????? ??????: ?????? ??????, ??????????? ????, ????????? ???????.
		for (int32 sx = -1; sx <= 1; sx += 2)
		{
			for (int32 sy = -1; sy <= 1; sy += 2)
			{
				AddBox(FVector(sx * HX, sy * HY, 0.0f), FVector(6.0f, 6.0f, 140.0f), CabinMatFrame);
				AddBox(FVector(sx * (HX - 4.0f), sy * HY, 0.0f), FVector(2.5f, 3.0f, 118.0f), MatSteel);
				AddSphere(FVector(sx * HX, sy * HY, TopZ), FVector(9.0f), MatSteel);
				AddSphere(FVector(sx * HX, sy * HY, BotZ), FVector(9.0f), MatSteel);
				AddSphere(FVector(sx * HX, sy * HY, TopZ), FVector(4.5f), sx == 1 ? MatLight : CabinMatCyan.Get());
			}
			AddBox(FVector(sx * HX, 0.0f, TopZ), FVector(6.0f, HY * 2.0f + 6.0f, 6.0f), CabinMatFrame);
			AddBox(FVector(sx * HX, 0.0f, BotZ), FVector(6.0f, HY * 2.0f + 6.0f, 6.0f), CabinMatFrame);
			AddBox(FVector(sx * (HX - 5.0f), 0.0f, TopZ + 3.5f), FVector(2.5f, HY * 2.0f - 18.0f, 2.5f), MatAccent);
		}
		for (int32 sy = -1; sy <= 1; sy += 2)
		{
			AddBox(FVector(0.0f, sy * HY, TopZ), FVector(HX * 2.0f + 6.0f, 6.0f, 6.0f), CabinMatFrame);
			AddBox(FVector(0.0f, sy * HY, BotZ), FVector(HX * 2.0f + 6.0f, 6.0f, 6.0f), CabinMatFrame);
			AddBox(FVector(-HX - 2.0f, sy * (HY - 6.0f), 30.0f), FVector(5.0f, 4.0f, 82.0f), MatAccent);
			AddBox(FVector(18.0f, sy * (HY - 3.0f), 26.0f), FVector(74.0f, 3.0f, 4.0f), sy < 0 ? CabinMatCyan.Get() : CabinMatAmber.Get());
		}

		// Front dashboard: raised into the forward view, slightly forward of the cage so it reads as an instrument panel.
		AddBox(FVector(HX + 1.0f, 0.0f, -23.0f), FVector(8.0f, 140.0f, 28.0f), CabinMatPanel);
		AddBox(FVector(HX - 2.0f, 0.0f, -7.5f), FVector(12.0f, 144.0f, 4.5f), MatSteel);
		AddBox(FVector(HX - 3.5f, 0.0f, -5.0f), FVector(10.0f, 136.0f, 2.0f), MatAccent);
		AddBox(FVector(HX - 1.0f, 0.0f, -38.5f), FVector(8.0f, 136.0f, 3.0f), MatDark);
		// Bezel and screen plate behind the HUD widget (the widget itself is attached to CabinRoot just in front).
		AddBox(FVector(HX - 3.0f, 0.0f, -20.5f), FVector(3.0f, 74.0f, 23.0f), MatSteel);
		AddBox(FVector(HX - 4.6f, 0.0f, -20.5f), FVector(1.2f, 70.0f, 20.5f), MatDimCyan);

		// Round side gauges (cylinders with axis along X towards the pilot).
		for (int32 sy = -1; sy <= 1; sy += 2)
		{
			AddCyl(FVector(HX - 4.4f, sy * 49.0f, -20.0f), FRotator(90.0f, 0.0f, 0.0f), FVector(16.0f, 16.0f, 3.0f), MatSteel);
			AddCyl(FVector(HX - 5.6f, sy * 49.0f, -20.0f), FRotator(90.0f, 0.0f, 0.0f), FVector(11.0f, 11.0f, 2.0f), MatDark);
			AddSphere(FVector(HX - 6.8f, sy * 49.0f, -20.0f), FVector(5.0f), sy < 0 ? CabinMatCyan.Get() : CabinMatAmber.Get());
			AddBox(FVector(HX - 5.2f, sy * 43.0f, -11.5f), FVector(2.0f, 10.0f, 2.0f), sy < 0 ? CabinMatGreen.Get() : MatRed);
		}
		// Toggle lights on the lower lip under the screen.
		for (int32 i = -3; i <= 3; ++i)
		{
			UMaterialInstanceDynamic* DotMat = CabinMatAmber.Get();
			if (i % 3 == 0) DotMat = MatRed;
			else if (i % 3 == 2) DotMat = CabinMatGreen.Get();
			AddBox(FVector(HX - 5.4f, static_cast<float>(i) * 10.5f, -36.2f), FVector(2.2f, 4.4f, 4.4f), DotMat);
		}

		// Cockpit HUD widget attached to the dashboard (armor, hull, ammo, objective, score); Boss mode only.
		BossCabinHud = CreateWidget<UEllicBossCabinWidget>(this, UEllicBossCabinWidget::StaticClass());
		if (BossCabinHud)
		{
			BossCabinHudComp = NewObject<UWidgetComponent>(P, TEXT("EllicBossCabinHudComp"));
			BossCabinHudComp->SetupAttachment(CabinRoot);
			BossCabinHudComp->RegisterComponent();
			BossCabinHudComp->SetWidgetSpace(EWidgetSpace::World);
			BossCabinHudComp->SetDrawSize(FVector2D(900.0f, 285.0f));
			BossCabinHudComp->SetBlendMode(EWidgetBlendMode::Transparent);
			BossCabinHudComp->SetBackgroundColor(FLinearColor(0.0f, 0.0f, 0.0f, 0.0f));
			BossCabinHudComp->SetTwoSided(true);
			BossCabinHudComp->SetRelativeLocationAndRotation(FVector(HX - 5.8f, 0.0f, HudScreenLocalZ), FRotator(0.0f, 180.0f, 0.0f));
			BossCabinHudComp->SetRelativeScale3D(FVector(0.066f));
			BossCabinHudComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			BossCabinHudComp->SetCastShadow(false);
			BossCabinHudComp->SetWidget(BossCabinHud);
			BossCabinHudComp->SetVisibility(false, true);
		}

		bCabinCreated = true;
		UE_LOG(LogTemp, Log, TEXT("EllicArena: local cabin created (eye %.0f,%.0f,%.0f; gun %.0f,%.0f,%.0f)"),
			EyeLoc.X, EyeLoc.Y, EyeLoc.Z, GunLoc.X, GunLoc.Y, GunLoc.Z);
	}
	if (bCabinCreated && CabinRoot)
	{
		// Cabin is attached to the gun (ELLIC gun transform = VRPawn "Audio" component):
		//   * XY position and yaw follow the gun (the cabin looks where the gun points);
		//   * height is taken from the headset eye, with the cabin lowered so the HUD window sits below eye level.
		USceneComponent* CameraCompNow = FindPawnComponent(P, TEXT("Camera"));
		USceneComponent* GunCompNow = FindClientGunSource(P);
		if (!CameraCompNow || !GunCompNow)
		{
			return;
		}
		FVector EyeNow = CameraCompNow->GetComponentLocation();
		FVector GunNow = GunCompNow->GetComponentLocation();
		const FVector GunFwd = GunCompNow->GetForwardVector();
		float Yaw = GunCompNow->GetComponentRotation().Yaw;
		if (FMath::Abs(GunFwd.X) + FMath::Abs(GunFwd.Y) > 1e-3f)
		{
			Yaw = FMath::RadiansToDegrees(FMath::Atan2(GunFwd.Y, GunFwd.X));
		}
		if (bFakeCabinTest)
		{
			// Desktop test without a headset: synthetic gun 10 cm right of the view axis, below the eyes.
			EyeNow = P->GetActorLocation() + FVector(0.0f, 0.0f, 170.0f);
			GunNow = EyeNow + FVector(0.0f, 10.0f, -22.0f);
			Yaw = CameraCompNow->GetComponentRotation().Yaw;
		}
		// Cabin 10 cm left of the gun so the dashboard/HUD sit slightly left of the gun axis.
		const FVector RightVec = FRotationMatrix(FRotator(0.0f, Yaw, 0.0f)).GetScaledAxis(EAxis::Y);
		// Cabin is lowered well below eye level: the HUD window centre sits 60 cm below the eyes, so the
		// straight-ahead view (real room / arena) stays completely clear; the pilot tilts the head down
		// to read the dashboard (ELLIC armor/hull, ammo, objective, score).
		const float CabinWindowBelowEye = 60.0f;
		const FVector Loc(GunNow.X - RightVec.X * 10.0f, GunNow.Y - RightVec.Y * 10.0f, EyeNow.Z - CabinWindowBelowEye - HudScreenLocalZ);
		CabinRoot->SetWorldLocationAndRotation(Loc, FRotator(0.0f, Yaw, 0.0f), false, nullptr, ETeleportType::TeleportPhysics);
	}
}

void AEllicArenaPlayerController::UpdateBossCabinHud(APawn* InPawn, AEllicArenaGameState* GS, float DeltaSeconds)
{
	if (!GS || !GS->bBossMode)
	{
		if (BossCabinHudComp)
		{
			BossCabinHudComp->SetVisibility(false, true);
		}
		return;
	}
	if (!BossCabinHudComp || !BossCabinHud)
	{
		return;
	}
	if (!CachedBossVisuals.IsValid())
	{
		if (UWorld* World = GetWorld())
		{
			for (TActorIterator<AEllicBossVisuals> It(World); It; ++It)
			{
				CachedBossVisuals = *It;
				break;
			}
		}
	}
	BossCabinHudComp->SetVisibility(true, true);
	BossHudTimer -= DeltaSeconds;
	if (BossHudTimer <= 0.0f)
	{
		BossHudTimer = 0.1f;
		FBossCabinState St;
		if (AEllicBossVisuals* Vis = CachedBossVisuals.Get())
		{
			St = Vis->GetCabinState(ArenaSlot);
		}
		St.Slot = ArenaSlot;
		BossCabinHud->RefreshCabin(St);
	}
}

void AEllicArenaPlayerController::UpdateLocalLaser(const FVector& AimStart, const FVector& AimDir, bool bPlaying)
{
	if (!LaserSightMesh)
	{
		return;
	}
	if (!bPlaying || AimDir.IsNearlyZero())
	{
		LaserSightMesh->SetVisibility(false);
		return;
	}
	const FVector Dir = AimDir.GetSafeNormal();
	const FVector Start = AimStart + Dir * 18.0f;
	const float MaxLen = 3500.0f;
	FVector End = AimStart + Dir * MaxLen;
	if (Dir.Z < -0.01f)
	{
		const float T = (2.0f - AimStart.Z) / Dir.Z;
		if (T > 15.0f && T < MaxLen)
		{
			End = AimStart + Dir * T;
		}
	}
	UpdateRay(LaserSightMesh, Start, End, 1.1f);
}

void AEllicArenaPlayerController::UpdateLocalClientInput(APawn* P, AEllicArenaGameState* GS, float DeltaSeconds)
{
	if (!P || !GS)
	{
		return;
	}

	// В Boss-режиме старый робот-аватар меньше (0.72 от 1.4 м); в старой арене — обычный масштаб.
	SetBossRobotScale(GS->bBossMode ? 0.72f : 1.0f);

	// Client must look through its own VRPawn CameraComponent; otherwise on a remote client the
	// PlayerCameraManager can stay without a ViewTarget and render the world from (0,0,0).
	if (IsLocalController() && !HasAuthority() && GetViewTarget() != P)
	{
		UE_LOG(LogTemp, Log, TEXT("EllicArena: client view target -> pawn %s (was %s)"), *P->GetName(), GetViewTarget() ? *GetViewTarget()->GetName() : TEXT("null"));
		SetViewTargetWithBlend(P, 0.0f);
	}

	// The legacy VRPawn widget is hidden and replaced by the arena UI. Keep its collision off:
	// it sits just in front of the camera and can otherwise steal the left-hand interaction ray.
	if (OldVrWidgetComp)
	{
		if (OldVrWidgetComp->IsVisible() || OldVrWidgetComp->GetCollisionEnabled() != ECollisionEnabled::NoCollision)
		{
			OldVrWidgetComp->SetVisibility(false, true);
			OldVrWidgetComp->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		}
	}

	UpdateLocalCabin(P);
	UpdateBossCabinHud(P, GS, DeltaSeconds);
	const bool bPlaying = GS->bBossMode ? GetBossRoundPhase() == TEXT("playing") : GS->Phase == EEllicArenaPhase::Playing;
	if (GS->bBossMode)
	{
		// Boss has one authoritative magazine in Python. Never reset it to zero or earn it by walking.
		const AEllicBossVisuals* Vis = CachedBossVisuals.Get();
		SetLocalAmmo(P, bPlaying && Vis ? Vis->GetCabinState(ArenaSlot).PilotMag : 0);
	}
	if (!bPawnInputInitialized)
	{
		P->DisableInput(this);
		bPawnInputInitialized = true;
		bPawnInputEnabled = false;
	}
	if (bPlaying != bPawnInputEnabled)
	{
		if (bPlaying && !bBossPilotLocal)
		{
			// Ввод VRPawn нужен для перемещения/телепорта шлема; огонь в Boss-режиме идёт
			// через ServerSetBossFireHeld (курок читает контроллер), патроны/урон считает HTML-сервер.
			P->EnableInput(this);
			bPawnInputEnabled = true;
		}
		else
		{
			P->DisableInput(this);
			bPawnInputEnabled = false;
		}
	}

	// Movement-based ammo: every ~3 m of actual path travelled adds +1 round, max 10.
	// Standing still gives nothing: tiny headset jitter (< 8 cm between committed points) is ignored.
	// Movement is measured from the headset (camera) position on the floor plane, so both physical
	// room-scale walking and teleport locomotion count, including walking back and forth in a room.
	// While the magazine is full accumulated distance is reset so surplus walking is not banked.
	constexpr int32 MaxAmmo = 10;
	constexpr float AmmoDistanceStep = 300.0f;
	constexpr float MoveCommitStep = 8.0f;

	auto GetTrackedFloorPosition = [this, P]() -> FVector
	{
		FVector Pos = P->GetActorLocation();
		if (USceneComponent* Cam = FindPawnComponent(P, TEXT("Camera")))
		{
			Pos = Cam->GetComponentLocation();
		}
		Pos.Z = 0.0f;
		return Pos;
	};

	if (!GS->bBossMode && bPlaying && !bWasPlayingForAmmo)
	{
		// Each match starts without rounds; the first bullets are earned by walking.
		SetLocalAmmo(P, 0);
		MoveAmmoLastPoint = GetTrackedFloorPosition();
		MoveAmmoAccum = 0.0f;
		bMoveAmmoInit = true;
	}
	bWasPlayingForAmmo = !GS->bBossMode && bPlaying;

	if (!GS->bBossMode && bPlaying && bMoveAmmoInit)
	{
		const FVector Pos = GetTrackedFloorPosition();
		const float Dist = FVector::Dist2D(Pos, MoveAmmoLastPoint);
		int32 Ammo = ReadLocalAmmo(P);
		if (Ammo >= MaxAmmo)
		{
			// Full magazine: do not bank distance for later, just follow the player.
			MoveAmmoAccum = 0.0f;
			MoveAmmoLastPoint = Pos;
		}
		else if (Dist >= MoveCommitStep)
		{
			// Commit one travelled segment (cap a single segment to 15 m against coordinate glitches).
			MoveAmmoAccum += FMath::Min(Dist, 1500.0f);
			MoveAmmoLastPoint = Pos;
			if (MoveAmmoAccum >= AmmoDistanceStep)
			{
				int32 Gain = FMath::FloorToInt(MoveAmmoAccum / AmmoDistanceStep);
				Gain = FMath::Min(Gain, MaxAmmo - Ammo);
				Ammo += Gain;
				SetLocalAmmo(P, Ammo);
				if (Ammo >= MaxAmmo)
				{
					MoveAmmoAccum = 0.0f;
				}
				else
				{
					MoveAmmoAccum -= AmmoDistanceStep * static_cast<float>(Gain);
				}
			}
		}
	}

	if (bAutoWalkTest && bPlaying)
	{
		if (!bAutoWalkInit)
		{
			bAutoWalkInit = true;
			AutoWalkBase = P->GetActorLocation();
			AutoWalkPhase = 0.0f;
			AutoWalkLogTimer = 0.0f;
			UE_LOG(LogTemp, Warning, TEXT("EllicArena walk-test start: AMMO=%d"), ReadLocalAmmo(P));
		}
		AutoWalkPhase += DeltaSeconds;
		if (bAutoFireTest)
		{
			// ????-???? ????: ????????? ???? ?????? ?????? (???????? ???? ? ?????? ????????? ?????),
			// ??? ???? ??????? ????? ?? ?????? ?? ??????, ????? ????-?????? ??????? ? ?????????.
			P->SetActorLocation(AutoWalkBase + FVector(FMath::Cos(AutoWalkPhase * 3.2f) * 40.0f, FMath::Sin(AutoWalkPhase * 3.2f) * 40.0f, 0.0f), false, nullptr, ETeleportType::TeleportPhysics);
		}
		else
		{
			const float Offset = FMath::Sin(AutoWalkPhase * 1.1f) * 260.0f;
			P->SetActorLocation(AutoWalkBase + FVector(Offset, 0.0f, 0.0f), false, nullptr, ETeleportType::TeleportPhysics);
		}
		AutoWalkLogTimer += DeltaSeconds;
		if (AutoWalkLogTimer >= 1.0f)
		{
			AutoWalkLogTimer = 0.0f;
			UE_LOG(LogTemp, Warning, TEXT("EllicArena walk-test: AMMO=%d posX=%.0f"), ReadLocalAmmo(P), P->GetActorLocation().X);
		}
	}

	const bool bMenuVisible = GS->bBossMode ? GetBossRoundPhase() == TEXT("results") : GS->Phase != EEllicArenaPhase::Playing;

	if (HudWidget)
	{
		HudWidget->Refresh(this, GS, DeltaSeconds);
	}
	if (HudWidgetComp)
	{
		// Старый HUD (время/старый счёт) — только в старой арене; в Boss-режиме все показания в кабине.
		HudWidgetComp->SetVisibility(bPlaying && !GS->bBossMode, true);
	}

	if (MenuWidgetComp)
	{
		if (bMenuVisible != bMenuVisibleLast)
		{
			MenuWidgetComp->SetVisibility(bMenuVisible, true);
			MenuWidgetComp->SetCollisionEnabled(bMenuVisible ? ECollisionEnabled::QueryOnly : ECollisionEnabled::NoCollision);
			if (bMenuVisible)
			{
				MenuWidgetComp->SetCollisionResponseToChannel(ECC_Visibility, ECR_Block);
			}
			bMenuVisibleLast = bMenuVisible;
		}
	}
	if (MenuWidget && bMenuVisible)
	{
		MenuWidget->Refresh(this, GS);
	}

	// Sync the local left-hand and aim pose to the server at ~30 Hz. The legacy VRPawn
	// blueprint timer is not reliable enough on its own (HandLeft_Rep may stay at the pawn
	// origin), so the server updates HandLeft_Rep/LeftHandTransform directly from this RPC.
	PoseSyncTimer += DeltaSeconds;
	if (PoseSyncTimer >= 0.033f)
	{
		PoseSyncTimer = 0.0f;
		USceneComponent* AimSourceForSync = FindClientLeftAimSource(P);
		USceneComponent* HandSourceForSync = FindClientLeftHandPositionSource(P);
		USceneComponent* HeadSourceForSync = FindPawnComponentExact(P, TEXT("HeadMountedDisplayMesh"));
		if (!HeadSourceForSync)
		{
			HeadSourceForSync = FindPawnComponent(P, TEXT("Camera"));
		}
		if (AimSourceForSync && HandSourceForSync && HeadSourceForSync)
		{
			FVector SentHeadLoc = HeadSourceForSync->GetComponentLocation();
			FRotator SentHeadRot = HeadSourceForSync->GetComponentRotation();
			if (bAutoFireTest && GS->bBossMode)
			{
				// ????-????: ?????? ?????? ??????? ? ?????????? ?????? ???????? (?????????? ????????? ?????????????).
				SentHeadLoc = P->GetActorLocation() + FVector(0.0f, 0.0f, 170.0f);
				float BestYaw = SentHeadRot.Yaw;
				float BestDistSq = TNumericLimits<float>::Max();
				if (AEllicBossVisuals* Vis = CachedBossVisuals.Get())
				{
					const FVector Center = GS->ArenaCenter;
					for (const FBossHunterVis& H : Vis->GetHunters())
					{
						if (!H.bAlive) continue;
						const FVector Target(Center.X + H.Rel.X, Center.Y + H.Rel.Y, SentHeadLoc.Z);
						const float D2 = FVector::DistSquared2D(SentHeadLoc, Target);
						if (D2 < BestDistSq)
						{
							BestDistSq = D2;
							const FVector D = Target - SentHeadLoc;
							BestYaw = FMath::RadiansToDegrees(FMath::Atan2(D.Y, D.X));
						}
					}
				}
				SentHeadRot = FRotator(0.0f, BestYaw, 0.0f);
			}
			ServerUpdateLeftPose(HandSourceForSync->GetComponentLocation(), HandSourceForSync->GetComponentRotation(),
				AimSourceForSync->GetComponentLocation(), AimSourceForSync->GetForwardVector(),
				SentHeadLoc, SentHeadRot);
		}
	}

	// Keep VRPawn's big robot avatar (Head_Rep, mesh kaino_mech) and the replicated hand
	// representations driven from our replicated pose, independent of the buggy blueprint tick.
	if (UWorld* World = GetWorld())
	{
		for (TActorIterator<APawn> It(World); It; ++It)
		{
			APawn* OtherPawn = *It;
			if (!OtherPawn || !OtherPawn->GetClass()->GetName().Contains(TEXT("VRPawn")))
			{
				continue;
			}
			if (OtherPawn == P)
			{
				ConfigureVRPawnAvatar(OtherPawn, true);
				if (GS && GS->bBossMode)
				{
					// ? Boss-?????? ????? ????? ? ??????: ?????? ????????? ???? VRPawn (??????/???? ? ??????)
					// ????????? ????? ? ?? ????? ? ?? ????? ?????? ??????????? ??? ??????.
					for (UActorComponent* LocalComp : OtherPawn->GetComponents())
					{
						UStaticMeshComponent* LocalMesh = Cast<UStaticMeshComponent>(LocalComp);
						if (!LocalMesh) continue;
						const FString LocalName = LocalMesh->GetName();
						if (LocalName.Equals(TEXT("HeadMountedDisplayMesh")) || LocalName.Equals(TEXT("HandLeft")) || LocalName.Equals(TEXT("HandRight")))
						{
							LocalMesh->SetVisibility(false, true);
							LocalMesh->SetHiddenInGame(true);
						}
					}
				}
				continue;
			}
			ConfigureVRPawnAvatar(OtherPawn, false);
			const APlayerState* PS = OtherPawn->GetPlayerState();
			const int32 OtherSlot = GS->bBossMode ? (PS ? PS->GetPlayerId() - 1 : -1)
				: (ArenaSlot >= 0 ? AEllicArenaGameState::OtherSlot(ArenaSlot) : -1);
			FTransform LeftHandXf = FTransform::Identity;
			FTransform RobotXf = FTransform::Identity;
			bool bHasPose = false;
			if (GS && OtherSlot >= 0
				&& GS->SlotLeftHandTransforms.Num() > OtherSlot && GS->SlotHeadTransforms.Num() > OtherSlot)
			{
				const FTransform& HeadT = GS->SlotHeadTransforms[OtherSlot];
				if (HeadT.GetLocation().SizeSquared() > 1.0f)
				{
					LeftHandXf = GS->SlotLeftHandTransforms[OtherSlot];
					RobotXf = HeadT;
					bHasPose = true;
				}
			}
			ApplyVRPawnAvatarPose(OtherPawn, false, LeftHandXf, RobotXf, bHasPose);
		}
	}

	// ---- Left controller only: UI clicks and arena calibration share the left trigger ----
	// The right controller is fixed on the ELLIC frame, so it is never used for UI/calibration.
	USceneComponent* AimSource = FindClientLeftAimSource(P);
	const FVector AimStart = AimSource ? AimSource->GetComponentLocation() : P->GetActorLocation();
	const FVector AimDir = AimSource ? AimSource->GetForwardVector() : FVector::ForwardVector;
	USceneComponent* GunSource = FindClientGunSource(P);
	const FVector GunStart = GunSource ? GunSource->GetComponentLocation() : AimStart;
	const FVector GunDir = GunSource ? GunSource->GetForwardVector() : AimDir;
	UpdateLocalLaser(GunStart, GunDir, bPlaying);

	const bool bCanCalibrate = (GS->Phase == EEllicArenaPhase::WaitingForPlayers || GS->Phase == EEllicArenaPhase::SideSelect);
	if (bPlaying)
	{
		AutoFireElapsed += DeltaSeconds;
	}
	else
	{
		AutoFireElapsed = 0.0f;
	}
	// Авто-тест огня: циклически нажимает/отпускает курок раз в ~2.2 с (пауза/возобновление
	// стрельбы для сквозной проверки; огонь разрешён и на месте, и на ходу).
	const bool bAutoFireNow = bAutoFireTest && bPlaying && FMath::Fmod(AutoFireElapsed, 2.2f) > 0.9f;
	const bool bLeftDown = IsLeftTriggerDown() || bAutoFireNow;
	// Режим «Босс»: непрерывный огонь пилота (курок зажат) уходит на сервер для HTML-босса.
	BossFireSyncTimer += DeltaSeconds;
	if (bLeftDown != bLastBossFireSent || BossFireSyncTimer >= 0.25f)
	{
		BossFireSyncTimer = 0.0f;
		bLastBossFireSent = bLeftDown;
		ServerSetBossFireHeld(bLeftDown && bPlaying);
	}
	if (!bLoggedLeftTriggerState || bLeftDown != bPrevLeftTrigger)
	{
		bLoggedLeftTriggerState = true;
		UE_LOG(LogTemp, Log, TEXT("EllicArena: left trigger %s"), bLeftDown ? TEXT("down") : TEXT("up"));
	}

	// Our own analytic ray vs the head-locked menu plane + direct button rectangle hit-test.
	// Only an actual enabled button counts as a UI hover: the huge panel must not swallow
	// the trigger when the player is aiming through it at the floor to calibrate the arena.
	bool bPanelHit = false;
	FVector PanelHitPoint = FVector::ZeroVector;
	EEllicSide HoveredSide = EEllicSide::None;
	bool bHoverRestart = false;
	bool bHoverMainMenu = false;
	if (bMenuVisible && MenuWidgetComp && MenuWidgetComp->IsVisible() && MenuWidget)
	{
		const FTransform MenuT = MenuWidgetComp->GetComponentTransform();
		const FVector LocalStart = MenuT.InverseTransformPosition(AimStart);
		const FVector LocalDir = MenuT.InverseTransformVectorNoScale(AimDir);
		if (FMath::Abs(LocalDir.X) > KINDA_SMALL_NUMBER)
		{
			const float PlaneT = -LocalStart.X / LocalDir.X;
			if (PlaneT > 0.0f)
			{
				const FVector LocalPoint = LocalStart + LocalDir * PlaneT;
				const FVector WorldPoint = MenuT.TransformPosition(LocalPoint);
				const float WorldDist = static_cast<float>(FVector::Dist(AimStart, WorldPoint));
				if (WorldDist <= 520.0f)
				{
					FVector2D Local2D;
					MenuWidgetComp->GetLocalHitLocation(WorldPoint, Local2D);
					const FVector2D DrawSize = MenuWidgetComp->GetDrawSize();
					if (Local2D.X >= 0.0f && Local2D.X <= DrawSize.X && Local2D.Y >= 0.0f && Local2D.Y <= DrawSize.Y)
					{
						bPanelHit = true;
						PanelHitPoint = WorldPoint;
						auto InsideRect = [&Local2D](const FBox2D& Rect) -> bool
						{
							return Local2D.X >= Rect.Min.X && Local2D.X <= Rect.Max.X
								&& Local2D.Y >= Rect.Min.Y && Local2D.Y <= Rect.Max.Y;
						};
						FBox2D Rect;
						if (GS->Phase == EEllicArenaPhase::SideSelect)
						{
							if (MenuWidget->GetSideButtonRect(EEllicSide::Sharks, Rect) && InsideRect(Rect))
							{
								HoveredSide = EEllicSide::Sharks;
							}
							else if (MenuWidget->GetSideButtonRect(EEllicSide::Robots, Rect) && InsideRect(Rect))
							{
								HoveredSide = EEllicSide::Robots;
							}
						}
						else if (GS->Phase == EEllicArenaPhase::Finished || (GS->bBossMode && GetBossRoundPhase() == TEXT("results")))
						{
							if (MenuWidget->GetRestartButtonRect(Rect) && InsideRect(Rect))
							{
								bHoverRestart = true;
							}
							else if (MenuWidget->GetMainMenuButtonRect(Rect) && InsideRect(Rect))
							{
								bHoverMainMenu = true;
							}
						}
					}
				}
			}
		}
	}

	// Cancel calibration if the phase no longer allows it.
	if (!bCanCalibrate && bCalibrating)
	{
		bCalibrating = false;
		bCalibValid = false;
		if (LeftRayMesh)
		{
			LeftRayMesh->SetVisibility(false);
		}
		if (GS->LocalVisuals)
		{
			GS->LocalVisuals->SetCalibrationPreview(false, FVector::ZeroVector, false);
		}
		bPreviewShown = false;
	}

	if (bLeftDown && !bPrevLeftTrigger)
	{
		// Rising edge of the left trigger (or left grip fallback): press a hovered enabled
		// menu button, otherwise start arena calibration when the current phase allows it.
		if (HoveredSide != EEllicSide::None)
		{
			UE_LOG(LogTemp, Log, TEXT("EllicArena: left trigger UI select side=%d (slot=%d phase=%d)"), static_cast<int32>(HoveredSide), ArenaSlot, static_cast<int32>(GS->Phase));
			RequestSelectSide(HoveredSide);
		}
		else if (bHoverRestart)
		{
			UE_LOG(LogTemp, Log, TEXT("EllicArena: left trigger UI restart (slot=%d)"), ArenaSlot);
			RequestRestartMatch();
		}
		else if (bHoverMainMenu)
		{
			RequestMainMenu();
			return;
		}
		else if (bCanCalibrate)
		{
			bCalibrating = true;
			bCalibValid = false;
			UE_LOG(LogTemp, Log, TEXT("EllicArena: calibration started (left trigger)"));
		}
		else if (bPlaying)
		{
			if (!GS->bBossMode)
			{
				// Старая арена: курок стреляет старым снарядом (свой магазин).
				const int32 Ammo = ReadLocalAmmo(P);
				if (Ammo > 0)
				{
					SetLocalAmmo(P, Ammo - 1);
					ServerEllicFire(GunStart, GunDir);
					UE_LOG(LogTemp, Log, TEXT("EllicArena: left trigger FIRE ammo %d -> %d"), Ammo, Ammo - 1);
				}
				else
				{
					UE_LOG(LogTemp, Log, TEXT("EllicArena: left trigger FIRE ignored - no ammo"));
				}
			}
			// В Boss-режиме огонь уже отправлен через ServerSetBossFireHeld: стреляет HTML-сервер,
			// расход патронов (лимит магазина) и урон охотникам считает он же.
		}
	}
	else if (!bLeftDown && bPrevLeftTrigger)
	{
		// Falling edge of the left trigger.
		if (bCalibrating)
		{
			UE_LOG(LogTemp, Log, TEXT("EllicArena: calibration released valid=%d point=(%.0f,%.0f) aim=(%.2f,%.2f,%.2f)"),
				bCalibValid ? 1 : 0, CalibPoint.X, CalibPoint.Y, AimDir.X, AimDir.Y, AimDir.Z);
			// Server recomputes the floor point from its replicated HandLeft_Rep (updated from
			// our pose RPC) and the left aim direction; the local point is the fallback.
			RequestSetArenaCenterFromLeftHand(CalibPoint, bCalibValid, AimDir);
			bCalibrating = false;
			bCalibValid = false;
			if (LeftRayMesh)
			{
				LeftRayMesh->SetVisibility(false);
			}
			if (GS->LocalVisuals)
			{
				GS->LocalVisuals->SetCalibrationPreview(false, FVector::ZeroVector, false);
			}
			bPreviewShown = false;
		}
	}
	bPrevLeftTrigger = bLeftDown;

	if (bCanCalibrate && bCalibrating)
	{
		// Held left trigger: thin ray to the floor + preview ring around the future center.
		// Origin comes from the tracked HandLeft (same data replicated into server HandLeft_Rep),
		// direction from the controller aim pose.
		USceneComponent* OriginSource = FindClientLeftHandPositionSource(P);
		if (AimSource)
		{
			const FVector Origin = OriginSource ? OriginSource->GetComponentLocation() : AimSource->GetComponentLocation();
			const FVector Dir = AimSource->GetForwardVector();
			bool bValid = false;
			FVector HitPoint = FVector::ZeroVector;
			FVector RayEnd = Origin + Dir * 420.0f;
			if (Dir.Z < -0.05f)
			{
				const float T = -Origin.Z / Dir.Z;
				if (T > 20.0f)
				{
					FVector FloorPoint = Origin + Dir * T;
					FloorPoint.Z = 0.0f;
					RayEnd = Origin + Dir * FMath::Min(T, 4800.0f);
					if (T <= 4800.0f)
					{
						bValid = true;
						HitPoint = FloorPoint;
					}
				}
			}
			bCalibValid = bValid;
			if (bValid)
			{
				CalibPoint = HitPoint;
				if (LeftRayMesh && RayMatGood)
				{
					LeftRayMesh->SetMaterial(0, RayMatGood);
				}
				UpdateRay(LeftRayMesh, Origin, HitPoint, 0.8f);
			}
			else
			{
				if (LeftRayMesh && RayMatBad)
				{
					LeftRayMesh->SetMaterial(0, RayMatBad);
				}
				UpdateRay(LeftRayMesh, Origin, RayEnd, 0.8f);
			}
			if (GS->LocalVisuals)
			{
				GS->LocalVisuals->SetCalibrationPreview(bValid, HitPoint, bValid);
				bPreviewShown = bValid;
			}
		}
	}
	else if (bMenuVisible)
	{
		// Pointer ray from the left controller.
		const FVector RayEnd = bPanelHit ? PanelHitPoint : AimStart + AimDir * 260.0f;
		if (LeftRayMesh && RayMatGood)
		{
			LeftRayMesh->SetMaterial(0, RayMatGood);
		}
		UpdateRay(LeftRayMesh, AimStart, RayEnd, 0.7f);
	}
	else
	{
		if (LeftRayMesh)
		{
			LeftRayMesh->SetVisibility(false);
		}
		if (bPreviewShown && GS->LocalVisuals)
		{
			GS->LocalVisuals->SetCalibrationPreview(false, FVector::ZeroVector, false);
			bPreviewShown = false;
		}
	}

	// ---- Optional command-line auto-test driver (does nothing in normal play) ----
	if (!AutoSide.IsEmpty() && ArenaSlot >= 0)
	{
		AutoThinkTimer -= DeltaSeconds;
		if (GS->Phase == EEllicArenaPhase::SideSelect)
		{
			if (AutoThinkTimer <= 0.0f)
			{
				AutoThinkTimer = 0.8f;
				if (bAutoCenterSet && !bAutoCenterSent)
				{
					bAutoCenterSent = true;
					RequestSetArenaCenter(FVector(AutoCenterX, AutoCenterY, 0.0f));
					UE_LOG(LogTemp, Log, TEXT("EllicArena: auto-test requesting arena center (%.0f, %.0f)"), AutoCenterX, AutoCenterY);
				}
				else if (!bAutoSelected)
				{
					bAutoSelected = true;
					const EEllicSide Want = AutoSide.Equals(TEXT("Sharks"), ESearchCase::IgnoreCase) ? EEllicSide::Sharks : EEllicSide::Robots;
					RequestSelectSide(Want);
					UE_LOG(LogTemp, Log, TEXT("EllicArena: auto-test selecting side %s"), *AutoSide);
				}
			}
		}
		else if (GS->Phase == EEllicArenaPhase::Playing)
		{
			if (AutoThinkTimer <= 0.0f)
			{
				AutoThinkTimer = 1.1f;
				if (bAutoRealShoot)
				{
					if (!bAutoAmmoInit)
					{
						bAutoAmmoInit = true;
						EllicSetAmmo(10);
					}
					EllicCallShoot();
					EllicLogState();
				}
				else
				{
					ServerEllicTestFire();
				}
			}
		}
		else if (GS->Phase == EEllicArenaPhase::Finished)
		{
			AutoFinishedTime += DeltaSeconds;
			const bool bSharks = GS->GetSide(ArenaSlot) == EEllicSide::Sharks;
			if (bSharks && !bAutoRestartSent && AutoFinishedTime > 2.0f)
			{
				bAutoRestartSent = true;
				RequestRestartMatch();
				UE_LOG(LogTemp, Log, TEXT("EllicArena: auto-test requesting restart"));
			}
		}
		if (GS->Phase != EEllicArenaPhase::Finished)
		{
			AutoFinishedTime = 0.0f;
		}
	}
}

void AEllicArenaPlayerController::UpdateHostStatus(AEllicArenaGameState* GS, float DeltaSeconds)
{
	if (!ServerStatusWidget)
	{
		ServerStatusWidget = CreateWidget<UEllicServerStatusWidget>(this, UEllicServerStatusWidget::StaticClass());
		if (ServerStatusWidget)
		{
			ServerStatusWidget->SetController(this);
			ServerStatusWidget->AddToViewport(100);
			ServerStatusWidget->SetAnchorsInViewport(FAnchors(0.0f, 0.0f, 1.0f, 1.0f));
			ServerStatusWidget->SetAlignmentInViewport(FVector2D(0.0f, 0.0f));
			ServerStatusWidget->SetVisibility(ESlateVisibility::Visible);
			bShowMouseCursor = true;
			FInputModeGameAndUI InputMode;
			SetInputMode(InputMode);
			UE_LOG(LogTemp, Log, TEXT("EllicArena: server status widget created (netmode=%d, gs=%d)"), static_cast<int32>(GetNetMode()), GS ? 1 : 0);
		}
		else
		{
			UE_LOG(LogTemp, Warning, TEXT("EllicArena: failed to create server status widget"));
		}
	}
	if (ServerStatusWidget)
	{
		ServerStatusWidget->Refresh(GS, DeltaSeconds);
	}
	AvatarConfigTimer += DeltaSeconds;
	if (AvatarConfigTimer >= 0.25f)
	{
		AvatarConfigTimer = 0.0f;
		if (UWorld* World = GetWorld())
		{
			for (TActorIterator<APawn> It(World); It; ++It)
			{
				APawn* FoundPawn = *It;
				if (FoundPawn && FoundPawn->GetClass()->GetName().Contains(TEXT("VRPawn")))
				{
					ConfigureVRPawnAvatar(FoundPawn, false);
				}
			}
		}
	}
	if (!bLoggedHostStatus)
	{
		bLoggedHostStatus = true;
		UE_LOG(LogTemp, Log, TEXT("EllicArena: host status tick active (local=%d, netmode=%d, netconn=%s)"), IsLocalController() ? 1 : 0, static_cast<int32>(GetNetMode()), GetNetConnection() ? TEXT("yes") : TEXT("no"));
	}
}

void AEllicArenaPlayerController::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (!IsLocalController())
	{
		return;
	}

	AEllicArenaGameState* GS = GetWorld() ? GetWorld()->GetGameState<AEllicArenaGameState>() : nullptr;

	if (IsServerHostController())
	{
		UpdateHostStatus(GS, DeltaSeconds);
		return;
	}

#if PLATFORM_ANDROID
	UpdatePassthrough(DeltaSeconds);
#endif

	APawn* P = GetPawn();
	if (!P)
	{
		return;
	}
	if (bHasPendingTeleport)
	{
		P->SetActorLocationAndRotation(PendingTeleportLocation, PendingTeleportRotation, false, nullptr, ETeleportType::TeleportPhysics);
		bHasPendingTeleport = false;
	}
	if (bPendingBossPlacement)
	{
		BossPlacementDelay -= DeltaSeconds;
		USceneComponent* Camera = FindPawnComponent(P, TEXT("Camera"));
		if (BossPlacementDelay <= 0.0f && Camera)
		{
			const FVector Offset = Camera->GetComponentLocation() - P->GetActorLocation();
			if (Offset.ContainsNaN()) return;
			const FVector Location = BossPlacementFloor - FVector(Offset.X, Offset.Y, 0.0f);
			P->SetActorLocation(Location, false, nullptr, ETeleportType::TeleportPhysics);
			SetViewTargetWithBlend(P, 0.0f);
			bPendingBossPlacement = false;
			ServerBossPlaced(Location, Camera->GetComponentLocation());
		}
	}
	if (!bLocalUiInitialized)
	{
		EnsureLocalUi();
	}
	if (bLocalUiInitialized)
	{
		UpdateLocalClientInput(P, GS, DeltaSeconds);
	}
}

void AEllicArenaPlayerController::RequestSelectSide(EEllicSide Side)
{
	if (Side == EEllicSide::None)
	{
		return;
	}
	ServerSelectSide(Side);
}

void AEllicArenaPlayerController::RequestRestartMatch()
{
	ServerRestartMatch();
}

FString AEllicArenaPlayerController::GetBossRoundPhase() const
{
	if (const AEllicBossGameMode* GM = GetWorld() ? GetWorld()->GetAuthGameMode<AEllicBossGameMode>() : nullptr)
	{
		return GM->GetBossPhase();
	}
	if (const AEllicBossVisuals* Vis = CachedBossVisuals.Get())
	{
		return Vis->GetCabinState().Phase;
	}
	return TEXT("lobby");
}

void AEllicArenaPlayerController::RequestOpenBossHall()
{
	if (AEllicBossGameMode* GM = GetWorld() ? GetWorld()->GetAuthGameMode<AEllicBossGameMode>() : nullptr)
	{
		GM->OpenHall();
	}
}

void AEllicArenaPlayerController::RequestMainMenu()
{
	if (!IsLocalController()) return;
	if (UEllicHeadsetJoinSubsystem* Join = GetGameInstance()->GetSubsystem<UEllicHeadsetJoinSubsystem>()) Join->CancelJoining();
	// Leave only this machine's session; returning on a headset must not reset other participants.
	auto Travel = [WeakThis = TWeakObjectPtr<AEllicArenaPlayerController>(this)](FName, bool)
	{
		if (AEllicArenaPlayerController* PC = WeakThis.Get())
		{
			UGameplayStatics::OpenLevel(PC, FName(TEXT("/Game/levels/menu")));
		}
	};
	IOnlineSubsystem* Online = IOnlineSubsystem::Get();
	IOnlineSessionPtr Sessions = Online ? Online->GetSessionInterface() : nullptr;
	if (!Sessions.IsValid() || !Sessions->GetNamedSession(NAME_GameSession)
		|| !Sessions->DestroySession(NAME_GameSession, FOnDestroySessionCompleteDelegate::CreateLambda(Travel)))
	{
		Travel(NAME_GameSession, false);
	}
}

void AEllicArenaPlayerController::RequestSetArenaCenter(const FVector& Center)
{
	ServerSetArenaCenter(Center);
}

void AEllicArenaPlayerController::RequestSetArenaCenterFromLeftHand(const FVector& FallbackCenter, bool bFallbackValid, const FVector& AimDirection)
{
	ServerSetArenaCenterFromHand(FallbackCenter, bFallbackValid, AimDirection);
}

void AEllicArenaPlayerController::RequestServerStartMatch()
{
	if (AEllicBossGameMode* Boss = GetWorld() ? GetWorld()->GetAuthGameMode<AEllicBossGameMode>() : nullptr)
	{
		Boss->SendControlAction(Boss->GetBossPhase() == TEXT("results") ? TEXT("restart_round") : TEXT("start"));
		return;
	}
	if (AEllicArenaGameMode* GM = GetWorld() ? GetWorld()->GetAuthGameMode<AEllicArenaGameMode>() : nullptr)
	{
		GM->HandleServerStartMatch();
	}
}

void AEllicArenaPlayerController::RequestServerStopMatch()
{
	if (AEllicBossGameMode* Boss = GetWorld() ? GetWorld()->GetAuthGameMode<AEllicBossGameMode>() : nullptr)
	{
		Boss->SendControlAction(Boss->GetBossPhase() == TEXT("results") ? TEXT("back_to_lobby") : TEXT("abort"));
		return;
	}
	if (AEllicArenaGameMode* GM = GetWorld() ? GetWorld()->GetAuthGameMode<AEllicArenaGameMode>() : nullptr)
	{
		GM->HandleServerStopMatch();
	}
}

bool AEllicArenaPlayerController::ServerEllicFire_Validate(FVector Origin, FVector Direction)
{
	return FMath::IsFinite(Origin.X) && FMath::IsFinite(Origin.Y) && FMath::IsFinite(Origin.Z)
		&& FMath::IsFinite(Direction.X) && FMath::IsFinite(Direction.Y) && FMath::IsFinite(Direction.Z)
		&& Direction.SizeSquared() <= 4.0f;
}

void AEllicArenaPlayerController::ServerEllicFire_Implementation(FVector Origin, FVector Direction)
{
	if (AEllicArenaGameMode* GM = GetWorld() ? GetWorld()->GetAuthGameMode<AEllicArenaGameMode>() : nullptr)
	{
		GM->HandlePlayerFire(this, Origin, Direction);
	}
}

bool AEllicArenaPlayerController::ServerSelectSide_Validate(EEllicSide Side)
{
	return Side == EEllicSide::Sharks || Side == EEllicSide::Robots;
}

void AEllicArenaPlayerController::ServerSelectSide_Implementation(EEllicSide Side)
{
	if (AEllicArenaGameMode* GM = GetWorld() ? GetWorld()->GetAuthGameMode<AEllicArenaGameMode>() : nullptr)
	{
		GM->HandleSelectSide(this, Side);
	}
}

bool AEllicArenaPlayerController::ServerRestartMatch_Validate()
{
	return true;
}

void AEllicArenaPlayerController::ServerRestartMatch_Implementation()
{
	if (AEllicArenaGameMode* GM = GetWorld() ? GetWorld()->GetAuthGameMode<AEllicArenaGameMode>() : nullptr)
	{
		GM->HandleRestartMatch(this);
	}
}

bool AEllicArenaPlayerController::ServerSetArenaCenter_Validate(FVector Center)
{
	return FMath::IsFinite(Center.X) && FMath::IsFinite(Center.Y) && FMath::IsFinite(Center.Z);
}

void AEllicArenaPlayerController::ServerSetArenaCenter_Implementation(FVector Center)
{
	if (AEllicArenaGameMode* GM = GetWorld() ? GetWorld()->GetAuthGameMode<AEllicArenaGameMode>() : nullptr)
	{
		GM->HandleSetArenaCenter(this, Center);
	}
}

bool AEllicArenaPlayerController::ServerSetArenaCenterFromHand_Validate(FVector FallbackCenter, bool bFallbackValid, FVector AimDirection)
{
	return FMath::IsFinite(FallbackCenter.X) && FMath::IsFinite(FallbackCenter.Y) && FMath::IsFinite(FallbackCenter.Z)
		&& FMath::IsFinite(AimDirection.X) && FMath::IsFinite(AimDirection.Y) && FMath::IsFinite(AimDirection.Z);
}

void AEllicArenaPlayerController::ServerSetArenaCenterFromHand_Implementation(FVector FallbackCenter, bool bFallbackValid, FVector AimDirection)
{
	if (AEllicArenaGameMode* GM = GetWorld() ? GetWorld()->GetAuthGameMode<AEllicArenaGameMode>() : nullptr)
	{
		GM->HandleSetArenaCenterFromHand(this, FallbackCenter, bFallbackValid, AimDirection);
	}
}

void AEllicArenaPlayerController::ServerSetBossFireHeld_Implementation(bool bHeld)
{
	bServerBossFireHeld = bHeld;
}

void AEllicArenaPlayerController::ServerUpdateLeftPose_Implementation(FVector HandLocation, FRotator HandRotation, FVector AimLocation, FVector AimDirection, FVector HeadLocation, FRotator HeadRotation)
{
	if (!FMath::IsFinite(HandLocation.X) || !FMath::IsFinite(HandLocation.Y) || !FMath::IsFinite(HandLocation.Z)
		|| !FMath::IsFinite(AimDirection.X) || !FMath::IsFinite(AimDirection.Y) || !FMath::IsFinite(AimDirection.Z)
		|| !FMath::IsFinite(HeadLocation.X) || !FMath::IsFinite(HeadLocation.Y) || !FMath::IsFinite(HeadLocation.Z))
	{
		return;
	}
	ServerLeftHandLocation = HandLocation;
	ServerLeftHandRotation = HandRotation;
	ServerLeftAimDirection = AimDirection.GetSafeNormal();
	if (ServerLeftAimDirection.IsNearlyZero())
	{
		ServerLeftAimDirection = FVector::ForwardVector;
	}
	ServerHeadLocation = HeadLocation;
	ServerHeadRotation = HeadRotation;
	bHasServerLeftPose = true;
	bHasServerHeadPose = true;
	LastServerHeadPoseAt = FPlatformTime::Seconds();

	const FTransform HandTransform(HandRotation, HandLocation, FVector::OneVector);
	const FTransform RobotTransform = MakeRobotTransform(HeadLocation, HeadRotation);

	if (AEllicArenaGameState* GS = GetWorld() ? GetWorld()->GetGameState<AEllicArenaGameState>() : nullptr)
	{
		const int32 Slot = GetArenaSlot();
		if (Slot >= 0 && GS->SlotLeftHandTransforms.Num() > Slot && GS->SlotHeadTransforms.Num() > Slot)
		{
			GS->SlotLeftHandTransforms[Slot] = HandTransform;
			GS->SlotHeadTransforms[Slot] = RobotTransform;
			GS->ForceNetUpdate();
		}
	}

	APawn* ControlledPawn = GetPawn();
	if (!ControlledPawn)
	{
		return;
	}
	if (FStructProperty* Prop = FindFProperty<FStructProperty>(ControlledPawn->GetClass(), FName(TEXT("LeftHandTransform"))))
	{
		if (Prop->Struct == TBaseStructure<FTransform>::Get())
		{
			*Prop->ContainerPtrToValuePtr<FTransform>(ControlledPawn) = HandTransform;
		}
	}
	ApplyVRPawnAvatarPose(ControlledPawn, false, HandTransform, RobotTransform, true);
	ControlledPawn->ForceNetUpdate();
}

void AEllicArenaPlayerController::ClientTeleportPawn_Implementation(FVector Location, FRotator Rotation)
{
	if (APawn* P = GetPawn())
	{
		P->SetActorLocationAndRotation(Location, Rotation, false, nullptr, ETeleportType::TeleportPhysics);
	}
	else
	{
		bHasPendingTeleport = true;
		PendingTeleportLocation = Location;
		PendingTeleportRotation = Rotation;
	}
}

void AEllicArenaPlayerController::ClientPlaceBossPawn_Implementation(FVector FloorLocation)
{
	BossPlacementFloor = FloorLocation;
	BossPlacementDelay = 0.5f; // Let the headset tracking origin settle after map travel.
	bPendingBossPlacement = true;
}

void AEllicArenaPlayerController::ServerBossPlaced_Implementation(FVector PawnLocation, FVector HeadLocation)
{
	const AEllicArenaGameState* GS = GetWorld() ? GetWorld()->GetGameState<AEllicArenaGameState>() : nullptr;
	if (!GS || !GS->bBossMode || !GetPawn() || PawnLocation.ContainsNaN() || HeadLocation.ContainsNaN()
		|| PawnLocation.SizeSquared() > FMath::Square(1000000.0f)
		|| FVector::Dist2D(HeadLocation, GS->ArenaCenter) > 1200.0f) return;
	GetPawn()->SetActorLocation(PawnLocation, false, nullptr, ETeleportType::TeleportPhysics);
	bHeadsetReady = true;
	ForceNetUpdate();
	UE_LOG(LogTemp, Display, TEXT("EllicBoss: headset #%d placement acknowledged head=(%.0f,%.0f,%.0f)"), ArenaSlot + 1, HeadLocation.X, HeadLocation.Y, HeadLocation.Z);
}

void AEllicArenaPlayerController::ServerRecoverHeadset_Implementation()
{
	if (AEllicBossGameMode* GM = GetWorld() ? GetWorld()->GetAuthGameMode<AEllicBossGameMode>() : nullptr)
		GM->RecoverHeadset(this);
}

bool AEllicArenaPlayerController::ServerEllicTestFire_Validate()
{
	return true;
}

void AEllicArenaPlayerController::ServerEllicTestFire_Implementation()
{
	if (AEllicArenaGameMode* GM = GetWorld() ? GetWorld()->GetAuthGameMode<AEllicArenaGameMode>() : nullptr)
	{
		GM->DebugSpawnTestShot(this);
	}
}

void AEllicArenaPlayerController::EllicSelectSharks()
{
	RequestSelectSide(EEllicSide::Sharks);
}

void AEllicArenaPlayerController::EllicSelectRobots()
{
	RequestSelectSide(EEllicSide::Robots);
}

void AEllicArenaPlayerController::EllicRestart()
{
	RequestRestartMatch();
}

void AEllicArenaPlayerController::EllicSetCenter(float X, float Y)
{
	RequestSetArenaCenter(FVector(X, Y, 0.0f));
}

void AEllicArenaPlayerController::EllicTestFire()
{
	ServerEllicTestFire();
}

void AEllicArenaPlayerController::EllicCallShoot()
{
	APawn* P = GetPawn();
	if (!P)
	{
		return;
	}
	int32 Before = -1, After = -1;
	if (FIntProperty* Prop = FindFProperty<FIntProperty>(P->GetClass(), FName(TEXT("AMMO"))))
	{
		Before = Prop->GetPropertyValue_InContainer(P);
	}
	if (UFunction* ShootFn = P->FindFunction(FName(TEXT("shoot"))))
	{
		P->ProcessEvent(ShootFn, nullptr);
	}
	else
	{
		UE_LOG(LogTemp, Warning, TEXT("EllicArena debug: VRPawn has no function 'shoot'"));
	}
	if (FIntProperty* Prop = FindFProperty<FIntProperty>(P->GetClass(), FName(TEXT("AMMO"))))
	{
		After = Prop->GetPropertyValue_InContainer(P);
	}
	UE_LOG(LogTemp, Log, TEXT("EllicArena debug: called shoot on %s, AMMO %d -> %d"), *P->GetName(), Before, After);
}

void AEllicArenaPlayerController::EllicSetAmmo(int32 NewAmmo)
{
	if (APawn* P = GetPawn())
	{
		if (FIntProperty* Prop = FindFProperty<FIntProperty>(P->GetClass(), FName(TEXT("AMMO"))))
		{
			Prop->SetPropertyValue_InContainer(P, NewAmmo);
			UE_LOG(LogTemp, Log, TEXT("EllicArena debug: set AMMO=%d on %s"), NewAmmo, *P->GetName());
		}
	}
}

void AEllicArenaPlayerController::EllicLogState()
{
	const AEllicArenaGameState* GS = GetWorld() ? GetWorld()->GetGameState<AEllicArenaGameState>() : nullptr;
	int32 Ammo = -1;
	if (APawn* P = GetPawn())
	{
		if (FIntProperty* Prop = FindFProperty<FIntProperty>(P->GetClass(), FName(TEXT("AMMO"))))
		{
			Ammo = Prop->GetPropertyValue_InContainer(P);
		}
	}
	UE_LOG(LogTemp, Log, TEXT("EllicArena client state: slot=%d phase=%d center=(%.0f,%.0f) score=%d:%d timer=%.1f ammo=%d pawn=%s"),
		ArenaSlot, GS ? static_cast<int32>(GS->Phase) : -1, GS ? GS->ArenaCenter.X : 0.0f, GS ? GS->ArenaCenter.Y : 0.0f,
		GS ? GS->Score0 : 0, GS ? GS->Score1 : 0, GS ? GS->RemainingTime : 0.0f, Ammo, GetPawn() ? *GetPawn()->GetClass()->GetName() : TEXT("None"));
}
