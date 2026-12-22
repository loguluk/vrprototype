#include "EllicArenaPlayerController.h"
#include "EllicArenaGameState.h"
#include "EllicArenaGameMode.h"
#include "EllicArenaWidgets.h"
#include "EllicArenaActors.h"
#include "EllicArenaStyle.h"
#include "Components/WidgetComponent.h"
#include "Components/WidgetInteractionComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Camera/CameraComponent.h"
#include "GameFramework/Pawn.h"
#include "Engine/World.h"
#include "Engine/GameViewportClient.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "Net/UnrealNetwork.h"
#include "UObject/UnrealType.h"
#include "HAL/PlatformProcess.h"

#if PLATFORM_ANDROID
#include "PXR_HMDFunctionLibrary.h"
#include "PXR_Plugin_Types.h"
#endif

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
}

bool AEllicArenaPlayerController::IsServerHostController() const
{
	return GetNetMode() != NM_Client && GetNetConnection() == nullptr;
}

void AEllicArenaPlayerController::BeginPlay()
{
	Super::BeginPlay();

	if (IsLocalController() && !IsServerHostController())
	{
		FParse::Value(FCommandLine::Get(), TEXT("EllicAutoSide="), AutoSide);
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
	static bool bPicoResolved = false;
	static int32 (*PxrGetControllerInputStateFn)(uint32_t, PxrControllerInputState*) = nullptr;
	if (!bPicoResolved)
	{
		bPicoResolved = true;
		if (void* PxrHandle = FPlatformProcess::GetDllHandle(TEXT("libpxr_api.so")))
		{
			PxrGetControllerInputStateFn = reinterpret_cast<int32(*)(uint32_t, PxrControllerInputState*)>(
				FPlatformProcess::GetDllExport(PxrHandle, TEXT("Pxr_GetControllerInputState")));
		}
	}
	if (PxrGetControllerInputStateFn)
	{
		PxrControllerInputState State = {};
		// 0 = PICO left controller.
		if (PxrGetControllerInputStateFn(0, &State) == 0 && (State.triggerclickValue != 0 || State.triggerValue > 0.35f))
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
	InteractionComp = NewObject<UWidgetInteractionComponent>(P, TEXT("EllicUiInteraction"));
	InteractionComp->SetupAttachment(LeftAim);
	InteractionComp->RegisterComponent();
	// Custom hit result: we trace only our own menu component so the legacy VRPawn widget
	// (which sits 10 cm in front of the camera and is re-shown by the old blueprint) never
	// steals the pointer ray.
	InteractionComp->InteractionSource = EWidgetInteractionSource::Custom;
	InteractionComp->InteractionDistance = 520.0f;
	InteractionComp->TraceChannel = ECC_Visibility;
	InteractionComp->bEnableHitTesting = true;
	InteractionComp->bShowDebug = false;
	InteractionComp->PointerIndex = 0;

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

	// Lobby: do not let the old VR pawn fire or teleport until the match is running.
	P->DisableInput(this);
	bPawnInputInitialized = true;
	bPawnInputEnabled = false;

	bLocalUiInitialized = true;
	UE_LOG(LogTemp, Log, TEXT("EllicArena: local UI created on client slot=%d pawn=%s camera=%s aimSource=%s hud=%d menu=%d interaction=%d"),
		ArenaSlot, *P->GetClass()->GetName(), *CameraComp->GetName(), *LeftAim->GetName(),
		HudWidgetComp ? 1 : 0, MenuWidgetComp ? 1 : 0, InteractionComp ? 1 : 0);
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

void AEllicArenaPlayerController::UpdateLocalClientInput(APawn* P, AEllicArenaGameState* GS, float DeltaSeconds)
{
	if (!P || !GS)
	{
		return;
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

	const bool bPlaying = (GS->Phase == EEllicArenaPhase::Playing);
	if (!bPawnInputInitialized)
	{
		P->DisableInput(this);
		bPawnInputInitialized = true;
		bPawnInputEnabled = false;
	}
	if (bPlaying != bPawnInputEnabled)
	{
		if (bPlaying)
		{
			P->EnableInput(this);
		}
		else
		{
			P->DisableInput(this);
		}
		bPawnInputEnabled = bPlaying;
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

	if (bPlaying && !bWasPlayingForAmmo)
	{
		// Each match starts without rounds; the first bullets are earned by walking.
		SetLocalAmmo(P, 0);
		MoveAmmoLastPoint = GetTrackedFloorPosition();
		MoveAmmoAccum = 0.0f;
		bMoveAmmoInit = true;
	}
	bWasPlayingForAmmo = bPlaying;

	if (bPlaying && bMoveAmmoInit)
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
		const float Offset = FMath::Sin(AutoWalkPhase * 1.1f) * 260.0f;
		P->SetActorLocation(AutoWalkBase + FVector(Offset, 0.0f, 0.0f), false, nullptr, ETeleportType::TeleportPhysics);
		AutoWalkLogTimer += DeltaSeconds;
		if (AutoWalkLogTimer >= 1.0f)
		{
			AutoWalkLogTimer = 0.0f;
			UE_LOG(LogTemp, Warning, TEXT("EllicArena walk-test: AMMO=%d posX=%.0f"), ReadLocalAmmo(P), P->GetActorLocation().X);
		}
	}

	const bool bMenuVisible = (GS->Phase != EEllicArenaPhase::Playing);

	if (HudWidget)
	{
		HudWidget->Refresh(this, GS, DeltaSeconds);
	}
	if (HudWidgetComp)
	{
		// The HUD bar is only shown during the running match; lobby/result use the context menu panel.
		HudWidgetComp->SetVisibility(bPlaying, true);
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

	if (InteractionComp)
	{
		if (bMenuVisible && !bInteractionActive)
		{
			InteractionComp->Activate(true);
			bInteractionActive = true;
		}
		else if (!bMenuVisible && bInteractionActive)
		{
			InteractionComp->ReleasePointerKey(EKeys::LeftMouseButton);
			InteractionComp->Deactivate();
			bInteractionActive = false;
		}
	}

	// ---- Left controller only: UI clicks and arena calibration share the left trigger ----
	// The right controller is fixed on the ELLIC frame, so it is never used for UI/calibration.
	const bool bCanCalibrate = (GS->Phase == EEllicArenaPhase::WaitingForPlayers || GS->Phase == EEllicArenaPhase::SideSelect);
	const bool bLeftDown = IsLeftTriggerDown();

	if (!bLoggedLeftTriggerState || bLeftDown != bPrevLeftTrigger)
	{
		bLoggedLeftTriggerState = true;
		UE_LOG(LogTemp, Log, TEXT("EllicArena: left trigger %s"), bLeftDown ? TEXT("down") : TEXT("up"));
	}

	if (bInteractionActive && InteractionComp && MenuWidgetComp)
	{
		FHitResult MenuHit;
		if (bMenuVisible && MenuWidgetComp->IsVisible())
		{
			// Analytic ray vs the menu widget plane. This avoids physics traces hitting the
			// legacy VRPawn widget/geometry in front of the camera and is fully deterministic.
			const FVector Start = InteractionComp->GetComponentLocation();
			const FVector Dir = InteractionComp->GetForwardVector();
			const FTransform MenuT = MenuWidgetComp->GetComponentTransform();
			const FVector LocalStart = MenuT.InverseTransformPosition(Start);
			const FVector LocalDir = MenuT.InverseTransformVectorNoScale(Dir);
			if (FMath::Abs(LocalDir.X) > KINDA_SMALL_NUMBER)
			{
				const float PlaneT = -LocalStart.X / LocalDir.X;
				if (PlaneT > 0.0f)
				{
					const FVector LocalPoint = LocalStart + LocalDir * PlaneT;
					const FVector WorldPoint = MenuT.TransformPosition(LocalPoint);
					const float WorldDist = static_cast<float>(FVector::Dist(Start, WorldPoint));
					if (WorldDist <= InteractionComp->InteractionDistance)
					{
						FVector2D Local2D;
						MenuWidgetComp->GetLocalHitLocation(WorldPoint, Local2D);
						const FVector2D DrawSize = MenuWidgetComp->GetDrawSize();
						if (Local2D.X >= 0.0f && Local2D.X <= DrawSize.X && Local2D.Y >= 0.0f && Local2D.Y <= DrawSize.Y)
						{
							MenuHit.bBlockingHit = true;
							MenuHit.Component = MenuWidgetComp;
							MenuHit.Location = WorldPoint;
							MenuHit.ImpactPoint = WorldPoint;
							MenuHit.TraceStart = Start;
							MenuHit.TraceEnd = Start + Dir * WorldDist;
							MenuHit.Distance = WorldDist;
							MenuHit.Time = WorldDist / FMath::Max(InteractionComp->InteractionDistance, 1.0f);
						}
					}
				}
			}
		}
		InteractionComp->SetCustomHitResult(MenuHit);
	}

	const bool bHoverMenu = bMenuVisible && bInteractionActive && InteractionComp && MenuWidgetComp
		&& InteractionComp->GetHoveredWidgetComponent() == MenuWidgetComp;

	// Cancel pointer state if the menu disappears.
	if (!bMenuVisible && bUiPointerDown)
	{
		if (InteractionComp)
		{
			InteractionComp->ReleasePointerKey(EKeys::LeftMouseButton);
		}
		bUiPointerDown = false;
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
		// Rising edge of left trigger: if pointing at the UI panel, click the button;
		// otherwise start arena calibration (aim at floor, release to commit).
		if (bHoverMenu)
		{
			InteractionComp->PressPointerKey(EKeys::LeftMouseButton);
			bUiPointerDown = true;
			UE_LOG(LogTemp, Log, TEXT("EllicArena: left trigger UI press (slot=%d phase=%d)"), ArenaSlot, static_cast<int32>(GS->Phase));
		}
		else if (bCanCalibrate)
		{
			bCalibrating = true;
			bCalibValid = false;
			UE_LOG(LogTemp, Log, TEXT("EllicArena: calibration started (left trigger)"));
		}
	}
	else if (!bLeftDown && bPrevLeftTrigger)
	{
		// Falling edge of left trigger.
		if (bUiPointerDown)
		{
			if (InteractionComp)
			{
				InteractionComp->ReleasePointerKey(EKeys::LeftMouseButton);
			}
			bUiPointerDown = false;
		}
		if (bCalibrating)
		{
			UE_LOG(LogTemp, Log, TEXT("EllicArena: calibration released valid=%d point=(%.0f,%.0f)"), bCalibValid ? 1 : 0, CalibPoint.X, CalibPoint.Y);
			// Server recomputes the floor point from its replicated HandLeft_Rep origin and the
			// left aim direction; the local point is only a fallback if the replicated hand is
			// not ready yet.
			const USceneComponent* AimSource = FindClientLeftAimSource(P);
			const FVector AimDir = AimSource ? AimSource->GetForwardVector() : FVector::ForwardVector;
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
		// Origin comes from the tracked HandLeft (same data as server HandLeft_Rep), direction
		// from the controller aim pose.
		USceneComponent* AimSource = FindClientLeftAimSource(P);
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
	else if (bMenuVisible && InteractionComp)
	{
		// Pointer ray from the left controller: shows where the left trigger will click.
		const FVector Start = InteractionComp->GetComponentLocation();
		const FVector Dir = InteractionComp->GetForwardVector();
		float RayLen = 260.0f;
		if (bHoverMenu)
		{
			const FHitResult& Hit = InteractionComp->GetLastHitResult();
			if (Hit.bBlockingHit)
			{
				RayLen = FMath::Clamp(static_cast<float>((Hit.Location - Start).Size()), 10.0f, 500.0f);
			}
		}
		if (LeftRayMesh && RayMatGood)
		{
			LeftRayMesh->SetMaterial(0, RayMatGood);
		}
		UpdateRay(LeftRayMesh, Start, Start + Dir * RayLen, 0.7f);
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

#if PLATFORM_ANDROID
	if (!bPassthroughRequested && GetNetMode() == NM_Client)
	{
		const int32 R = UPICOXRHMDFunctionLibrary::PXR_SetSeeThroughBackground(true);
		if (R == 0)
		{
			bPassthroughRequested = true;
		}
	}
#endif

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
			ServerStatusWidget->AddToViewport(100);
			ServerStatusWidget->SetAnchorsInViewport(FAnchors(0.0f, 0.0f, 1.0f, 1.0f));
			ServerStatusWidget->SetAlignmentInViewport(FVector2D(0.0f, 0.0f));
			ServerStatusWidget->SetVisibility(ESlateVisibility::Visible);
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

void AEllicArenaPlayerController::RequestSetArenaCenter(const FVector& Center)
{
	ServerSetArenaCenter(Center);
}

void AEllicArenaPlayerController::RequestSetArenaCenterFromLeftHand(const FVector& FallbackCenter, bool bFallbackValid, const FVector& AimDirection)
{
	ServerSetArenaCenterFromHand(FallbackCenter, bFallbackValid, AimDirection);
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
