#include "EllicArenaGameMode.h"
#include "EllicArenaGameState.h"
#include "EllicArenaPlayerController.h"
#include "EllicArenaActors.h"
#include "EllicArenaStyle.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "GameFramework/GameSession.h"
#include "GameFramework/ProjectileMovementComponent.h"
#include "Camera/CameraActor.h"
#include "Camera/CameraComponent.h"
#include "InputCoreTypes.h"
#include "GameFramework/PlayerController.h"
#include "OnlineSubsystem.h"
#include "Interfaces/OnlineSessionInterface.h"
#include "Interfaces/OnlineIdentityInterface.h"
#include "OnlineSessionSettings.h"

AEllicArenaGameMode::AEllicArenaGameMode()
{
	PrimaryActorTick.bCanEverTick = true;
	PlayerControllerClass = AEllicArenaPlayerController::StaticClass();
	GameStateClass = AEllicArenaGameState::StaticClass();
	DefaultPawnClass = nullptr;
	HUDClass = nullptr;
	bStartPlayersAsSpectators = false;
}

void AEllicArenaGameMode::InitGame(const FString& MapName, const FString& Options, FString& ErrorMessage)
{
	Super::InitGame(MapName, Options, ErrorMessage);
	VRPawnClass = LoadClass<APawn>(nullptr, TEXT("/Game/blueprints/characters/VRPawn.VRPawn_C"));
	if (!VRPawnClass)
	{
		UE_LOG(LogTemp, Error, TEXT("EllicArena: failed to load VRPawn class /Game/blueprints/characters/VRPawn"));
	}
}

AEllicArenaGameState* AEllicArenaGameMode::GetArenaGS() const
{
	return GetWorld() ? GetWorld()->GetGameState<AEllicArenaGameState>() : nullptr;
}

APlayerController* AEllicArenaGameMode::GetSlotPC(int32 Slot) const
{
	return Slot == 0 ? Slot0PC.Get() : (Slot == 1 ? Slot1PC.Get() : nullptr);
}

int32 AEllicArenaGameMode::FindSlot(const APlayerController* PC) const
{
	if (!PC)
	{
		return -1;
	}
	if (Slot0PC == PC)
	{
		return 0;
	}
	if (Slot1PC == PC)
	{
		return 1;
	}
	return -1;
}

int32 AEllicArenaGameMode::FindFreeSlot() const
{
	if (!Slot0PC)
	{
		return 0;
	}
	if (!Slot1PC)
	{
		return 1;
	}
	return -1;
}

int32 AEllicArenaGameMode::NumRemotePlayers() const
{
	return (Slot0PC ? 1 : 0) + (Slot1PC ? 1 : 0);
}

EEllicSide AEllicArenaGameMode::GetSideOfSlot(int32 Slot) const
{
	const AEllicArenaGameState* GS = GetArenaGS();
	return GS ? GS->GetSide(Slot) : EEllicSide::None;
}

UClass* AEllicArenaGameMode::GetDefaultPawnClassForController_Implementation(AController* InController)
{
	if (InController && InController->GetNetConnection() == nullptr)
	{
		// The PC server / listen host does not play and does not get a VR pawn.
		return nullptr;
	}
	return VRPawnClass ? VRPawnClass.Get() : nullptr;
}

void AEllicArenaGameMode::HandleStartingNewPlayer_Implementation(APlayerController* NewPlayer)
{
	if (!NewPlayer)
	{
		return;
	}
	if (NewPlayer->GetNetConnection() == nullptr)
	{
		// Host controller: no player pawn, only the server status screen.
		return;
	}
	Super::HandleStartingNewPlayer_Implementation(NewPlayer);
}

void AEllicArenaGameMode::EnsureLanSession()
{
	if (bSessionAdjusted || GetNetMode() == NM_Client)
	{
		return;
	}
	bSessionAdjusted = true;

	IOnlineSubsystem* Online = IOnlineSubsystem::Get();
	if (!Online)
	{
		UE_LOG(LogTemp, Warning, TEXT("EllicArena: no online subsystem; LAN session not adjusted"));
		return;
	}
	IOnlineSessionPtr Sessions = Online->GetSessionInterface();
	if (!Sessions.IsValid())
	{
		return;
	}

	FNamedOnlineSession* Existing = Sessions->GetNamedSession(NAME_GameSession);
	FOnlineSessionSettings Settings;
	if (Existing)
	{
		Settings = Existing->SessionSettings;
	}
	Settings.NumPublicConnections = GetLanCapacity();
	Settings.NumPrivateConnections = 0;
	Settings.bIsLANMatch = true;
	Settings.bShouldAdvertise = true;
	Settings.bAllowJoinInProgress = true;
	Settings.bAllowInvites = false;
	Settings.bUsesPresence = false;
	Settings.bAllowJoinViaPresence = false;
	Settings.Set(FName(TEXT("ELLIC_MODE")), GetLanCapacity() > 3 ? FString(TEXT("Boss")) : FString(TEXT("Arena")), EOnlineDataAdvertisementType::ViaOnlineServiceAndPing);
	if (GameSession) GameSession->MaxPlayers = GetLanCapacity();

	if (Existing)
	{
		Sessions->DestroySession(NAME_GameSession);
	}
	const bool bCreated = Sessions->CreateSession(0, NAME_GameSession, Settings);
	if (bCreated)
	{
		Sessions->StartSession(NAME_GameSession);
		if (IOnlineIdentityPtr Identity = Online->GetIdentityInterface())
		{
			TSharedPtr<const FUniqueNetId> UserId = Identity->GetUniquePlayerId(0);
			if (UserId.IsValid())
			{
				Sessions->RegisterPlayer(NAME_GameSession, *UserId, false);
			}
		}
	}
	UE_LOG(LogTemp, Log, TEXT("EllicArena: LAN session ensured (created=%d, public=%d)"), bCreated ? 1 : 0, Settings.NumPublicConnections);
}

void AEllicArenaGameMode::BeginPlay()
{
	Super::BeginPlay();
	double TestSeconds = 0.0;
	if (FParse::Value(FCommandLine::Get(), TEXT("EllicMatchSeconds="), TestSeconds) && TestSeconds > 0.0)
	{
		TestMatchDuration = static_cast<float>(TestSeconds);
		UE_LOG(LogTemp, Warning, TEXT("EllicArena: TEST match duration overridden to %.1f s"), TestMatchDuration);
	}
	EnsureLanSession();
	if (GetNetMode() != NM_Client && GetWorld()->GetNetDriver())
	{
		if (!LanDiscovery.Open(true)) UE_LOG(LogTemp, Warning, TEXT("EllicLAN: cannot bind discovery UDP 14045; online LAN search remains available"));
	}

	// Старая арена всегда использует обычный масштаб робота (после переключения из Boss-режима).
	AEllicArenaPlayerController::SetBossRobotScale(1.0f);
	if (AEllicArenaGameState* GS = GetArenaGS())
	{
		GS->bBossMode = false;
		GS->Phase = EEllicArenaPhase::WaitingForPlayers;
		GS->RemainingTime = TestMatchDuration > 0.0f ? TestMatchDuration : EllicArenaConst::MatchDuration;
		GS->Score0 = GS->Score1 = 0;
		GS->Side0 = GS->Side1 = EEllicSide::None;
		GS->bSlot0Connected = GS->bSlot1Connected = false;
		GS->ArenaCenter = EllicArenaConst::DefaultCenter();
		GS->NetUpdateFrequency = 30.0f;
	}

	if (GetNetMode() != NM_Client)
	{
		SpawnServerSpectator();
		SpawnServerBackdrop();
	}
}

void AEllicArenaGameMode::SpawnServerSpectator()
{
	if (ServerSpectator || !GetWorld() || GetNetMode() == NM_Client)
	{
		return;
	}
	// Plain fixed camera actor for the server/spectator view. The old VRSpectator blueprint
	// is an interactive fly camera driven by Enhanced Input (WASD/mouse/gamepad); any gamepad
	// paired with the server PC (e.g. the ESP32 gamepad) continuously flew it around, which
	// looked like the whole server view flickering/jumping. A camera actor ignores all input.
	const FVector Center = EllicArenaConst::DefaultCenter();
	const FVector Loc(Center.X - 1500.0f, Center.Y, 420.0f);
	const FVector Target(Center.X, Center.Y, 80.0f);
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ACameraActor* Camera = GetWorld()->SpawnActor<ACameraActor>(ACameraActor::StaticClass(), Loc, (Target - Loc).Rotation(), Params);
	if (Camera)
	{
		Camera->SetActorTickEnabled(false);
		if (UCameraComponent* CamComp = Camera->GetCameraComponent())
		{
			CamComp->SetFieldOfView(90.0f);
			CamComp->bConstrainAspectRatio = false;
		}
		ServerSpectator = Camera;
		UE_LOG(LogTemp, Log, TEXT("EllicArena: fixed server spectator camera spawned at (%.0f,%.0f,%.0f)"), Loc.X, Loc.Y, Loc.Z);
		// PostLogin for the host may have run before GameMode::BeginPlay, so bind the view target here too.
		if (IsValid(HostPC))
		{
			HostPC->SetViewTargetWithBlend(ServerSpectator, 0.0f);
		}
	}
}

void AEllicArenaGameMode::SpawnServerBackdrop()
{
	if (ServerBackdrop || !GetWorld() || GetNetMode() == NM_Client)
	{
		return;
	}
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	ServerBackdrop = GetWorld()->SpawnActor<AEllicServerBackdrop>(AEllicServerBackdrop::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, Params);
	if (ServerBackdrop)
	{
		UE_LOG(LogTemp, Log, TEXT("EllicArena: server backdrop spawned"));
	}
}

void AEllicArenaGameMode::PlaceServerSpectatorAt(const FVector& Center)
{
	bServerCamFlyInitialized = false;
	if (!IsValid(ServerSpectator))
	{
		return;
	}
	const FVector C(Center.X, Center.Y, 0.0f);
	const FVector Loc(C.X - 1500.0f, C.Y, 420.0f);
	const FVector Target(C.X, C.Y, 80.0f);
	ServerSpectator->SetActorLocationAndRotation(Loc, (Target - Loc).Rotation(), false, nullptr, ETeleportType::TeleportPhysics);
}

void AEllicArenaGameMode::UpdateServerSpectatorFly(float DeltaSeconds)
{
	AEllicArenaGameState* GS = GetArenaGS();
	ACameraActor* Cam = Cast<ACameraActor>(ServerSpectator.Get());
	if (!GS || !Cam)
	{
		return;
	}
	if (GS->Phase != EEllicArenaPhase::Playing)
	{
		// Outside the match the server camera is the fixed overview of the arena centre.
		PlaceServerSpectatorAt(GS->ArenaCenter);
		return;
	}
	if (!bServerCamFlyInitialized)
	{
		bServerCamFlyInitialized = true;
		const FRotator R = Cam->GetActorRotation();
		ServerCamYaw = R.Yaw;
		ServerCamPitch = FMath::Clamp(R.Pitch, -80.0f, 80.0f);
	}
	if (!IsValid(HostPC))
	{
		// Even without a host controller, keep the camera level (no roll).
		Cam->SetActorRotation(FRotator(ServerCamPitch, ServerCamYaw, 0.0f));
		return;
	}
	if (HostPC->IsInputKeyDown(EKeys::R))
	{
		PlaceServerSpectatorAt(GS->ArenaCenter);
		return;
	}
	float Fwd = 0.0f, Right = 0.0f, Up = 0.0f, YawDelta = 0.0f, PitchDelta = 0.0f;
	if (HostPC->IsInputKeyDown(EKeys::W)) { Fwd += 1.0f; }
	if (HostPC->IsInputKeyDown(EKeys::S)) { Fwd -= 1.0f; }
	if (HostPC->IsInputKeyDown(EKeys::D)) { Right += 1.0f; }
	if (HostPC->IsInputKeyDown(EKeys::A)) { Right -= 1.0f; }
	if (HostPC->IsInputKeyDown(EKeys::E) || HostPC->IsInputKeyDown(EKeys::SpaceBar)) { Up += 1.0f; }
	if (HostPC->IsInputKeyDown(EKeys::Q) || HostPC->IsInputKeyDown(EKeys::LeftControl)) { Up -= 1.0f; }
	if (HostPC->IsInputKeyDown(EKeys::Left)) { YawDelta -= 1.0f; }
	if (HostPC->IsInputKeyDown(EKeys::Right)) { YawDelta += 1.0f; }
	if (HostPC->IsInputKeyDown(EKeys::Up)) { PitchDelta += 1.0f; }
	if (HostPC->IsInputKeyDown(EKeys::Down)) { PitchDelta -= 1.0f; }
	ServerCamYaw += YawDelta * 95.0f * DeltaSeconds;
	ServerCamPitch = FMath::Clamp(ServerCamPitch + PitchDelta * 75.0f * DeltaSeconds, -85.0f, 85.0f);
	const FRotator Rot(ServerCamPitch, ServerCamYaw, 0.0f);
	Cam->SetActorRotation(Rot);
	const FVector Forward = Rot.Vector();
	const FVector RightVec = FRotationMatrix(FRotator(0.0f, ServerCamYaw, 0.0f)).GetScaledAxis(EAxis::Y);
	FVector Move = Forward * Fwd + RightVec * Right + FVector::UpVector * Up;
	if (!Move.IsNearlyZero())
	{
		Move = Move.GetClampedToMaxSize(1.0f);
		const float Speed = HostPC->IsInputKeyDown(EKeys::LeftShift) ? 3600.0f : 1200.0f;
		Cam->SetActorLocation(Cam->GetActorLocation() + Move * Speed * DeltaSeconds, false, nullptr, ETeleportType::TeleportPhysics);
	}
}

void AEllicArenaGameMode::PostLogin(APlayerController* NewPlayer)
{
	Super::PostLogin(NewPlayer);
	if (!NewPlayer)
	{
		return;
	}

	if (NewPlayer->GetNetConnection() == nullptr)
	{
		HostPC = NewPlayer;
		if (IsValid(ServerSpectator))
		{
			NewPlayer->SetViewTargetWithBlend(ServerSpectator, 0.0f);
		}
		UE_LOG(LogTemp, Log, TEXT("EllicArena: host controller logged in (non-playing server host, spectator=%s)"), IsValid(ServerSpectator) ? TEXT("yes") : TEXT("no"));
		return;
	}

	const int32 Free = FindFreeSlot();
	if (Free < 0)
	{
		UE_LOG(LogTemp, Warning, TEXT("EllicArena: rejecting extra remote player, two slots are full"));
		if (GameSession)
		{
			GameSession->KickPlayer(NewPlayer, FText::FromString(TEXT("Сервер заполнен: уже подключены два шлема.")));
		}
		return;
	}

	if (Free == 0)
	{
		Slot0PC = NewPlayer;
	}
	else
	{
		Slot1PC = NewPlayer;
	}

	if (AEllicArenaPlayerController* APC = Cast<AEllicArenaPlayerController>(NewPlayer))
	{
		APC->SetArenaSlot(Free);
	}
	if (APawn* P = NewPlayer->GetPawn())
	{
		P->SetReplicates(true);
		P->SetReplicateMovement(true);
		AEllicArenaPlayerController::ConfigureVRPawnAvatar(P, false);
	}

	UE_LOG(LogTemp, Log, TEXT("EllicArena: remote player assigned slot %d (connected=%d)"), Free, NumRemotePlayers());
	ResetToWaiting(true);
}

void AEllicArenaGameMode::Logout(AController* Exiting)
{
	Super::Logout(Exiting);
	if (!Exiting)
	{
		return;
	}
	if (Exiting == HostPC)
	{
		HostPC = nullptr;
		return;
	}

	bool bWasRemote = false;
	if (Slot0PC == Exiting)
	{
		Slot0PC = nullptr;
		bWasRemote = true;
	}
	if (Slot1PC == Exiting)
	{
		Slot1PC = nullptr;
		bWasRemote = true;
	}

	if (bWasRemote)
	{
		UE_LOG(LogTemp, Log, TEXT("EllicArena: remote player disconnected; resetting match and keeping server alive (connected=%d)"), NumRemotePlayers());
		// Server keeps running. Remaining player sees "waiting for second player"; new/reconnecting headsets may join.
		ResetToWaiting(true);
	}
}

void AEllicArenaGameMode::ResetToWaiting(bool bRebuildGiftsNow)
{
	AEllicArenaGameState* GS = GetArenaGS();
	if (!GS)
	{
		return;
	}

	GS->Phase = (NumRemotePlayers() >= 2) ? EEllicArenaPhase::SideSelect : EEllicArenaPhase::WaitingForPlayers;
	GS->RemainingTime = TestMatchDuration > 0.0f ? TestMatchDuration : EllicArenaConst::MatchDuration;
	GS->Score0 = 0;
	GS->Score1 = 0;
	GS->Side0 = EEllicSide::None;
	GS->Side1 = EEllicSide::None;
	GS->bSlot0Connected = (Slot0PC != nullptr);
	GS->bSlot1Connected = (Slot1PC != nullptr);
	GS->PopupSerial++;
	GS->PopupSlot = -1;
	GS->PopupPoints = 0;

	DeactivateWanderers();
	ClearProjectiles();
	PlacePlayersAtSpawns();
	PlaceServerSpectatorAt(GS->ArenaCenter);
	if (bRebuildGiftsNow)
	{
		RebuildGifts();
	}
	GS->ForceNetUpdate();
}

void AEllicArenaGameMode::PlacePlayerAtSpawn(APlayerController* PC, int32 Slot)
{
	if (!PC)
	{
		return;
	}
	AEllicArenaGameState* GS = GetArenaGS();
	if (!GS)
	{
		return;
	}
	const FVector Loc = GS->GetSpawnLocation(Slot);
	const FRotator Rot = GS->GetSpawnRotation(Slot);
	if (APawn* P = PC->GetPawn())
	{
		P->SetActorLocationAndRotation(Loc, Rot, false, nullptr, ETeleportType::TeleportPhysics);
	}
	if (AEllicArenaPlayerController* APC = Cast<AEllicArenaPlayerController>(PC))
	{
		if (APC->GetNetConnection() != nullptr)
		{
			APC->ClientTeleportPawn(Loc, Rot);
		}
	}
}

void AEllicArenaGameMode::PlacePlayersAtSpawns()
{
	PlacePlayerAtSpawn(Slot0PC, 0);
	PlacePlayerAtSpawn(Slot1PC, 1);
}

void AEllicArenaGameMode::HandleSetArenaCenter(APlayerController* PC, const FVector& Center)
{
	AEllicArenaGameState* GS = GetArenaGS();
	if (!GS || !PC)
	{
		return;
	}
	if (FindSlot(PC) < 0)
	{
		UE_LOG(LogTemp, Warning, TEXT("EllicArena: calibration rejected - controller has no player slot"));
		return;
	}
	if (GS->Phase != EEllicArenaPhase::WaitingForPlayers && GS->Phase != EEllicArenaPhase::SideSelect)
	{
		UE_LOG(LogTemp, Warning, TEXT("EllicArena: calibration rejected - phase %d does not allow calibration"), static_cast<int32>(GS->Phase));
		return;
	}
	if (!FMath::IsFinite(Center.X) || !FMath::IsFinite(Center.Y))
	{
		UE_LOG(LogTemp, Warning, TEXT("EllicArena: calibration rejected - non-finite center"));
		return;
	}
	FVector C(Center.X, Center.Y, 0.0f);
	if (FMath::Abs(C.X) > 12000.0f || FMath::Abs(C.Y) > 12000.0f)
	{
		UE_LOG(LogTemp, Warning, TEXT("EllicArena: calibration rejected - center too far (%.0f, %.0f)"), C.X, C.Y);
		return;
	}

	GS->ArenaCenter = C;
	GS->ForceNetUpdate();
	ClearProjectiles();
	// Do NOT teleport the players here: the whole point of calibration is that the arena/ring
	// moves to the chosen point in the room. Teleporting the players together with the center
	// made the ring look stationary on the headset (the player moved with it). Players are
	// placed at the shared calibrated spawn point only when the match starts/resets.
	PlaceServerSpectatorAt(C);
	RebuildGifts();
	UE_LOG(LogTemp, Log, TEXT("EllicArena: arena center calibrated to (%.1f, %.1f)"), C.X, C.Y);
}

bool AEllicArenaGameMode::ComputeServerHandFloorPoint(AEllicArenaPlayerController* APC, APawn* Pawn, const FVector& AimDirection, FVector& OutPoint) const
{
	if (!Pawn)
	{
		return false;
	}
	// The ordinary MotionController component is local-only and never replicated. The VRPawn
	// blueprint replicates the left hand transform via HandLeft_Rep (driven by the client's
	// HandLeft transform), and our controller also pushes the left pose to the server every
	// frame so HandLeft_Rep/LeftHandTransform are up to date even if the legacy timer stalls.
	USceneComponent* HandRep = nullptr;
	for (UActorComponent* Comp : Pawn->GetComponents())
	{
		if (Comp && Comp->GetName().Equals(TEXT("HandLeft_Rep"), ESearchCase::IgnoreCase))
		{
			HandRep = Cast<USceneComponent>(Comp);
			break;
		}
	}
	FVector ClientHand = FVector::ZeroVector;
	FVector ClientAim = FVector::ForwardVector;
	const bool bHasPose = APC && APC->GetServerLeftPose(ClientHand, ClientAim);
	FVector Origin = HandRep ? HandRep->GetComponentLocation() : (bHasPose ? ClientHand : FVector::ZeroVector);
	if (bHasPose && (!HandRep || Origin.Z < 30.0f || FVector::Dist(Origin, ClientHand) > 250.0f))
	{
		// HandLeft_Rep is missing or still at its spawn/blueprint default: use the latest pose
		// received directly from the owning client controller.
		Origin = ClientHand;
	}
	FVector Dir = AimDirection.GetSafeNormal();
	if (Dir.IsNearlyZero() && bHasPose)
	{
		Dir = ClientAim.GetSafeNormal();
	}
	if (Dir.IsNearlyZero())
	{
		UE_LOG(LogTemp, Warning, TEXT("EllicArena: calibration aim direction is zero"));
		return false;
	}
	if (FVector::DistSquared(Origin, FVector::ZeroVector) < 1.0f || Origin.Z < 30.0f)
	{
		UE_LOG(LogTemp, Warning, TEXT("EllicArena: calibration hand origin not tracking yet (origin %.0f,%.0f,%.0f handrep=%d clientpose=%d)"),
			Origin.X, Origin.Y, Origin.Z, HandRep ? 1 : 0, bHasPose ? 1 : 0);
		return false;
	}
	if (Dir.Z >= -0.05f)
	{
		UE_LOG(LogTemp, Warning, TEXT("EllicArena: calibration aim not pointing down (origin %.0f,%.0f,%.0f dir %.2f,%.2f,%.2f)"),
			Origin.X, Origin.Y, Origin.Z, Dir.X, Dir.Y, Dir.Z);
		return false;
	}
	const float T = -Origin.Z / Dir.Z;
	if (T < 20.0f || T > 4800.0f)
	{
		UE_LOG(LogTemp, Warning, TEXT("EllicArena: calibration floor intersection out of range (T=%.0f origin %.0f,%.0f,%.0f)"),
			T, Origin.X, Origin.Y, Origin.Z);
		return false;
	}
	OutPoint = Origin + Dir * T;
	OutPoint.Z = 0.0f;
	UE_LOG(LogTemp, Log, TEXT("EllicArena: hand-rep floor point (%.1f, %.1f) from origin (%.0f,%.0f,%.0f) dir (%.2f,%.2f,%.2f) clientpose=%d handrep=%d"),
		OutPoint.X, OutPoint.Y, Origin.X, Origin.Y, Origin.Z, Dir.X, Dir.Y, Dir.Z, bHasPose ? 1 : 0, HandRep ? 1 : 0);
	return true;
}

void AEllicArenaGameMode::HandleSetArenaCenterFromHand(APlayerController* PC, const FVector& FallbackCenter, bool bFallbackValid, const FVector& AimDirection)
{
	if (!PC)
	{
		return;
	}
	FVector HandPoint = FVector::ZeroVector;
	if (ComputeServerHandFloorPoint(Cast<AEllicArenaPlayerController>(PC), PC->GetPawn(), AimDirection, HandPoint))
	{
		UE_LOG(LogTemp, Log, TEXT("EllicArena: calibration source=HandLeft_Rep"));
		HandleSetArenaCenter(PC, HandPoint);
		return;
	}
	if (bFallbackValid)
	{
		UE_LOG(LogTemp, Warning, TEXT("EllicArena: calibration source=client fallback (%.0f, %.0f)"), FallbackCenter.X, FallbackCenter.Y);
		HandleSetArenaCenter(PC, FallbackCenter);
		return;
	}
	UE_LOG(LogTemp, Warning, TEXT("EllicArena: calibration rejected - no valid HandLeft_Rep ray and no client fallback"));
}

void AEllicArenaGameMode::ConfigureAllPlayerAvatars()
{
	if (UWorld* World = GetWorld())
	{
		for (TActorIterator<APawn> It(World); It; ++It)
		{
			APawn* Pawn = *It;
			if (Pawn && Pawn->GetClass()->GetName().Contains(TEXT("VRPawn")))
			{
				AEllicArenaPlayerController::ConfigureVRPawnAvatar(Pawn, false);
			}
		}
	}
}

void AEllicArenaGameMode::HandleSelectSide(APlayerController* PC, EEllicSide Side)
{
	AEllicArenaGameState* GS = GetArenaGS();
	if (!GS || !PC || Side == EEllicSide::None)
	{
		return;
	}
	const int32 Slot = FindSlot(PC);
	if (Slot < 0 || GS->Phase != EEllicArenaPhase::SideSelect)
	{
		return;
	}
	const int32 Other = AEllicArenaGameState::OtherSlot(Slot);
	if (GS->GetSide(Other) == Side)
	{
		return;
	}
	if (GS->GetSide(Slot) == Side)
	{
		return;
	}
	GS->bSlot0Connected = (Slot0PC != nullptr);
	GS->bSlot1Connected = (Slot1PC != nullptr);
	if (Slot == 0)
	{
		GS->Side0 = Side;
	}
	else
	{
		GS->Side1 = Side;
	}
	UE_LOG(LogTemp, Log, TEXT("EllicArena: slot %d selected side %d"), Slot, static_cast<int32>(Side));

	if (GS->Side0 != EEllicSide::None && GS->Side1 != EEllicSide::None)
	{
		BeginMatch();
	}
	else
	{
		GS->ForceNetUpdate();
	}
}

void AEllicArenaGameMode::HandleRestartMatch(APlayerController* PC)
{
	AEllicArenaGameState* GS = GetArenaGS();
	if (!GS || !PC || FindSlot(PC) < 0)
	{
		return;
	}
	if (GS->Phase != EEllicArenaPhase::Finished)
	{
		return;
	}
	if (GS->Side0 == EEllicSide::None || GS->Side1 == EEllicSide::None || GS->Side0 == GS->Side1)
	{
		return;
	}
	BeginMatch();
}

void AEllicArenaGameMode::HandleServerStartMatch()
{
	AEllicArenaGameState* GS = GetArenaGS();
	if (!GS)
	{
		return;
	}
	if (GS->Phase == EEllicArenaPhase::Playing)
	{
		return;
	}
	const bool bHas0 = Slot0PC != nullptr;
	const bool bHas1 = Slot1PC != nullptr;
	if (!bHas0 && !bHas1)
	{
		UE_LOG(LogTemp, Warning, TEXT("EllicArena: server UI start rejected - no players connected"));
		return;
	}
	GS->bSlot0Connected = bHas0;
	GS->bSlot1Connected = bHas1;

	EEllicSide S0 = GS->Side0;
	EEllicSide S1 = GS->Side1;
	if (S0 == EEllicSide::None && S1 == EEllicSide::None)
	{
		S0 = bHas1 ? EEllicSide::Robots : EEllicSide::Sharks;
		S1 = (S0 == EEllicSide::Sharks) ? EEllicSide::Robots : EEllicSide::Sharks;
	}
	else if (S0 == EEllicSide::None)
	{
		S0 = (S1 == EEllicSide::Sharks) ? EEllicSide::Robots : EEllicSide::Sharks;
	}
	else if (S1 == EEllicSide::None || S1 == S0)
	{
		S1 = (S0 == EEllicSide::Sharks) ? EEllicSide::Robots : EEllicSide::Sharks;
	}
	GS->Side0 = S0;
	GS->Side1 = S1;
	GS->ForceNetUpdate();
	UE_LOG(LogTemp, Log, TEXT("EllicArena: server UI start match (slot0=%d slot1=%d, sides %d/%d)"),
		bHas0 ? 1 : 0, bHas1 ? 1 : 0, static_cast<int32>(S0), static_cast<int32>(S1));
	BeginMatch();
}

void AEllicArenaGameMode::HandleServerStopMatch()
{
	AEllicArenaGameState* GS = GetArenaGS();
	if (!GS)
	{
		return;
	}
	UE_LOG(LogTemp, Log, TEXT("EllicArena: server UI stop match (was phase %d)"), static_cast<int32>(GS->Phase));
	ResetToWaiting(true);
	PlaceServerSpectatorAt(GS->ArenaCenter);
}

void AEllicArenaGameMode::HandlePlayerFire(APlayerController* PC, const FVector& Origin, const FVector& Direction)
{
	AEllicArenaGameState* GS = GetArenaGS();
	UWorld* World = GetWorld();
	if (!GS || !World || !PC || GS->Phase != EEllicArenaPhase::Playing)
	{
		return;
	}
	const int32 Slot = FindSlot(PC);
	if (Slot < 0)
	{
		return;
	}
	APawn* P = PC->GetPawn();
	FVector Start = Origin;
	FVector Dir = Direction.GetSafeNormal();
	if (Dir.IsNearlyZero() || !FMath::IsFinite(Start.X) || !FMath::IsFinite(Start.Y) || !FMath::IsFinite(Start.Z))
	{
		return;
	}
	// Sanity clamp: the muzzle must be near the shooting player (or the arena spawn point).
	const FVector PlayerRef = P ? P->GetActorLocation() : GS->GetSpawnLocation(Slot);
	if (FVector::DistSquared(Start, PlayerRef) > FMath::Square(800.0f))
	{
		Start = PlayerRef + FVector(0.0f, 0.0f, 120.0f);
	}
	UClass* ProjClass = LoadClass<AActor>(nullptr, TEXT("/Game/VRTemplate/Blueprints/Projectile.Projectile_C"));
	if (!ProjClass)
	{
		return;
	}
	const FVector SpawnLoc = Start + Dir * 45.0f;
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Params.Owner = P ? static_cast<AActor*>(P) : static_cast<AActor*>(PC);
	Params.Instigator = P;
	AActor* Proj = World->SpawnActor<AActor>(ProjClass, SpawnLoc, Dir.Rotation(), Params);
	if (Proj)
	{
		if (P)
		{
			Proj->SetOwner(P);
		}
		Proj->SetInstigator(P);
		if (UProjectileMovementComponent* Move = Proj->FindComponentByClass<UProjectileMovementComponent>())
		{
			Move->InitialSpeed = 3200.0f;
			Move->MaxSpeed = 3200.0f;
			Move->Velocity = Dir * 3200.0f;
			Move->UpdateComponentVelocity();
			Move->Activate(true);
		}
		UE_LOG(LogTemp, Log, TEXT("EllicArena: player fire slot=%d from (%.0f,%.0f,%.0f) dir (%.2f,%.2f,%.2f)"), Slot, Start.X, Start.Y, Start.Z, Dir.X, Dir.Y, Dir.Z);
	}
}

void AEllicArenaGameMode::BeginMatch()
{
	AEllicArenaGameState* GS = GetArenaGS();
	if (!GS)
	{
		return;
	}
	GS->Phase = EEllicArenaPhase::Playing;
	GS->RemainingTime = TestMatchDuration > 0.0f ? TestMatchDuration : EllicArenaConst::MatchDuration;
	GS->Score0 = 0;
	GS->Score1 = 0;
	GS->PopupSerial++;
	GS->PopupSlot = -1;
	GS->PopupPoints = 0;

	ClearProjectiles();
	PlacePlayersAtSpawns();
	PlaceServerSpectatorAt(GS->ArenaCenter);
	SpawnWanderersIfNeeded();
	ActivateWanderers();
	RebuildGifts();
	GS->ForceNetUpdate();
	UE_LOG(LogTemp, Log, TEXT("EllicArena: match started (sides: slot0=%d slot1=%d, center %.0f,%.0f)"), static_cast<int32>(GS->Side0), static_cast<int32>(GS->Side1), GS->ArenaCenter.X, GS->ArenaCenter.Y);
}

void AEllicArenaGameMode::FinishMatch()
{
	AEllicArenaGameState* GS = GetArenaGS();
	if (!GS)
	{
		return;
	}
	GS->RemainingTime = 0.0f;
	GS->Phase = EEllicArenaPhase::Finished;
	FreezeWanderers(true);
	ClearProjectiles();
	GS->ForceNetUpdate();
	UE_LOG(LogTemp, Log, TEXT("EllicArena: match finished %d:%d"), GS->Score0, GS->Score1);
}

void AEllicArenaGameMode::RebuildGifts()
{
	for (AEllicGift* G : Gifts)
	{
		if (IsValid(G))
		{
			G->Destroy();
		}
	}
	Gifts.Reset();

	AEllicArenaGameState* GS = GetArenaGS();
	UWorld* World = GetWorld();
	if (!GS || !World)
	{
		return;
	}
	FVector Center = GS->ArenaCenter;
	Center.Z = 0.0f;

	static const FVector2D Offsets[EllicArenaConst::GiftCount] = {
		FVector2D(-650.0f, -450.0f),
		FVector2D(-180.0f, -620.0f),
		FVector2D(320.0f, -480.0f),
		FVector2D(710.0f, -140.0f),
		FVector2D(-720.0f, 70.0f),
		FVector2D(-260.0f, -160.0f),
		FVector2D(230.0f, 130.0f),
		FVector2D(680.0f, 380.0f),
		FVector2D(-540.0f, 520.0f),
		FVector2D(40.0f, 610.0f)
	};

	for (int32 i = 0; i < EllicArenaConst::GiftCount; ++i)
	{
		const float Size = 48.0f + static_cast<float>(i % 4) * 8.0f; // 48..72 cm, bottom edge always at 300 cm
		const FVector Pos = Center + FVector(Offsets[i].X, Offsets[i].Y, EllicArenaConst::GiftBottomZ + Size * 0.5f);
		const float Yaw = static_cast<float>((i * 37) % 70) - 35.0f;
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		AEllicGift* G = World->SpawnActor<AEllicGift>(AEllicGift::StaticClass(), Pos, FRotator(0.0f, Yaw, 0.0f), Params);
		if (G)
		{
			G->InitGift(static_cast<uint8>(i % 6), Size);
			Gifts.Add(G);
		}
	}
}

void AEllicArenaGameMode::SpawnWanderersIfNeeded()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}

	Wanderers.RemoveAll([](const TObjectPtr<AEllicWanderer>& W) { return !IsValid(W); });
	int32 Sharks = 0, Robots = 0, Creepers = 0;
	for (AEllicWanderer* W : Wanderers)
	{
		if (!W) continue;
		if (W->GetKind() == EEllicWandererKind::Shark) ++Sharks;
		else if (W->GetKind() == EEllicWandererKind::Robot) ++Robots;
		else ++Creepers;
	}

	auto SpawnOne = [this, World](EEllicWandererKind Kind, EEllicSide Side)
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		AEllicWanderer* W = World->SpawnActor<AEllicWanderer>(AEllicWanderer::StaticClass(), EllicArenaConst::DefaultCenter(), FRotator::ZeroRotator, Params);
		if (W)
		{
			W->InitWanderer(Kind, Side);
			Wanderers.Add(W);
		}
	};

	while (Sharks < EllicArenaConst::MobsPerSide) { SpawnOne(EEllicWandererKind::Shark, EEllicSide::Sharks); ++Sharks; }
	while (Robots < EllicArenaConst::MobsPerSide) { SpawnOne(EEllicWandererKind::Robot, EEllicSide::Robots); ++Robots; }
	while (Creepers < EllicArenaConst::CreeperCount) { SpawnOne(EEllicWandererKind::Creeper, EEllicSide::None); ++Creepers; }
}

void AEllicArenaGameMode::ActivateWanderers()
{
	for (AEllicWanderer* W : Wanderers)
	{
		if (IsValid(W))
		{
			W->ServerActivateAtRandomSpawn();
		}
	}
}

void AEllicArenaGameMode::DeactivateWanderers()
{
	for (AEllicWanderer* W : Wanderers)
	{
		if (IsValid(W))
		{
			W->ServerDeactivate();
		}
	}
}

void AEllicArenaGameMode::FreezeWanderers(bool bFreeze)
{
	for (AEllicWanderer* W : Wanderers)
	{
		if (IsValid(W))
		{
			W->ServerFreeze(bFreeze);
		}
	}
}

void AEllicArenaGameMode::ClearProjectiles()
{
	for (auto& Pair : Projectiles)
	{
		if (AActor* A = Pair.Key.Get())
		{
			if (IsValid(A))
			{
				A->Destroy();
			}
		}
	}
	Projectiles.Reset();

	if (UWorld* World = GetWorld())
	{
		for (TActorIterator<AActor> It(World); It; ++It)
		{
			AActor* A = *It;
			if (IsValid(A) && A->GetClass()->GetName().Equals(TEXT("Projectile_C")))
			{
				A->Destroy();
			}
		}
	}
}

int32 AEllicArenaGameMode::ResolveShooterSlot(AActor* Proj, const FVector& SpawnLoc) const
{
	if (!Proj)
	{
		return -1;
	}
	TArray<AActor*, TInlineAllocator<4>> Candidates;
	if (AActor* Inst = Proj->GetInstigator())
	{
		Candidates.AddUnique(Inst);
	}
	if (AActor* OwnerActor = Proj->GetOwner())
	{
		Candidates.AddUnique(OwnerActor);
	}

	for (AActor* Cand : Candidates)
	{
		AActor* Cur = Cand;
		for (int32 Depth = 0; Depth < 3 && Cur; ++Depth)
		{
			if (APlayerController* APC = Cast<APlayerController>(Cur))
			{
				const int32 Slot = FindSlot(APC);
				if (Slot >= 0)
				{
					return Slot;
				}
			}
			if (APawn* Pawn = Cast<APawn>(Cur))
			{
				if (APlayerController* APC = Cast<APlayerController>(Pawn->GetController()))
				{
					const int32 Slot = FindSlot(APC);
					if (Slot >= 0)
					{
						return Slot;
					}
				}
			}
			Cur = Cur->GetOwner();
		}
	}

	// Fallback: the shooter's VR pawn is at the muzzle, so the nearest player pawn is reliable.
	int32 BestSlot = -1;
	float BestDist = 900.0f;
	for (int32 Slot = 0; Slot < GetSlotCount(); ++Slot)
	{
		APlayerController* PC = GetSlotPC(Slot);
		APawn* P = PC ? PC->GetPawn() : nullptr;
		if (P)
		{
			const float D = FVector::Dist(P->GetActorLocation(), SpawnLoc);
			if (D < BestDist)
			{
				BestDist = D;
				BestSlot = Slot;
			}
		}
	}
	return BestSlot;
}

void AEllicArenaGameMode::AwardScore(int32 ScorerSlot, int32 Points)
{
	AEllicArenaGameState* GS = GetArenaGS();
	if (!GS || Points <= 0 || (ScorerSlot != 0 && ScorerSlot != 1))
	{
		return;
	}
	if (ScorerSlot == 0)
	{
		GS->Score0 += Points;
	}
	else
	{
		GS->Score1 += Points;
	}
	GS->PopupSerial++;
	GS->PopupSlot = ScorerSlot;
	GS->PopupPoints = Points;
	GS->ForceNetUpdate();
	UE_LOG(LogTemp, Log, TEXT("EllicArena: slot %d scored +%d -> %d:%d"), ScorerSlot, Points, GS->Score0, GS->Score1);
}

void AEllicArenaGameMode::KillWanderer(AEllicWanderer* Wanderer, int32 ScorerSlot, const FVector& HitPoint)
{
	AEllicArenaGameState* GS = GetArenaGS();
	if (!GS || !IsValid(Wanderer) || !Wanderer->IsAliveActive())
	{
		return;
	}
	const EEllicWandererKind Kind = Wanderer->GetKind();
	const EEllicSide OwnerSide = Wanderer->GetOwnerSide();
	const EEllicSide ShooterSide = GetSideOfSlot(ScorerSlot);
	if (OwnerSide != EEllicSide::None && OwnerSide == ShooterSide)
	{
		return; // own mob is immune
	}
	const int32 Points = (Kind == EEllicWandererKind::Creeper) ? EllicArenaConst::CreeperPoints : EllicArenaConst::MobPoints;
	const FVector Loc = Wanderer->GetHitCenter();
	const FLinearColor Color = (Kind == EEllicWandererKind::Creeper)
		? FLinearColor(0.15f, 0.95f, 0.35f, 1.0f)
		: EllicArena::SideColor(OwnerSide);
	Wanderer->ServerKill(ScorerSlot);
	AwardScore(ScorerSlot, Points);
	GS->MulticastBurst(Loc, Color, static_cast<uint8>(EEllicFxStyle::Firework));
}

void AEllicArenaGameMode::KillGift(AEllicGift* Gift, const FVector& HitPoint)
{
	AEllicArenaGameState* GS = GetArenaGS();
	if (!GS || !IsValid(Gift))
	{
		return;
	}
	const FVector Loc = Gift->GetActorLocation();
	const FLinearColor Color = Gift->GetGiftColor();
	Gifts.Remove(Gift);
	GS->MulticastBurst(Loc, Color, static_cast<uint8>(EEllicFxStyle::Tinsel));
	Gift->Destroy();
	UE_LOG(LogTemp, Log, TEXT("EllicArena: gift destroyed, gifts left=%d"), Gifts.Num());
}

void AEllicArenaGameMode::UpdateProjectiles(float DeltaSeconds)
{
	UWorld* World = GetWorld();
	AEllicArenaGameState* GS = GetArenaGS();
	if (!World || !GS)
	{
		return;
	}

	TSet<AActor*> Current;
	for (TActorIterator<AActor> It(World); It; ++It)
	{
		AActor* A = *It;
		if (IsValid(A) && A->GetClass()->GetName().Equals(TEXT("Projectile_C")))
		{
			Current.Add(A);
		}
	}

	// Remove stale tracks.
	for (auto It = Projectiles.CreateIterator(); It; ++It)
	{
		AActor* A = It.Key().Get();
		if (!IsValid(A) || !Current.Contains(A))
		{
			It.RemoveCurrent();
		}
	}

	if (GS->Phase != EEllicArenaPhase::Playing)
	{
		for (AActor* A : Current)
		{
			if (IsValid(A))
			{
				A->Destroy();
			}
		}
		Projectiles.Reset();
		return;
	}

	// Register new projectiles.
	for (AActor* A : Current)
	{
		if (!IsValid(A) || Projectiles.Contains(A))
		{
			continue;
		}
		FProjectileTrack Track;
		Track.Actor = A;
		Track.Start = A->GetActorLocation();
		Track.Prev = Track.Start;
		Track.Travel = 0.0f;
		Track.Age = 0.0f;
		Track.ShooterSlot = ResolveShooterSlot(A, Track.Start);
		if (Track.ShooterSlot < 0)
		{
			if (!bLoggedUnresolvedOwner)
			{
				bLoggedUnresolvedOwner = true;
				UE_LOG(LogTemp, Warning, TEXT("EllicArena: could not resolve projectile shooter (Owner=%s, Instigator=%s); projectile ignored"),
					A->GetOwner() ? *A->GetOwner()->GetName() : TEXT("None"),
					A->GetInstigator() ? *A->GetInstigator()->GetName() : TEXT("None"));
			}
			A->Destroy();
			continue;
		}
		Projectiles.Add(A, Track);
		UE_LOG(LogTemp, Log, TEXT("EllicArena: projectile registered slot=%d owner=%s instigator=%s start=(%.0f,%.0f,%.0f)"),
			Track.ShooterSlot,
			A->GetOwner() ? *A->GetOwner()->GetName() : TEXT("None"),
			A->GetInstigator() ? *A->GetInstigator()->GetName() : TEXT("None"),
			Track.Start.X, Track.Start.Y, Track.Start.Z);
	}

	// Boss-режим: у «шариков» мехбота другая логика попаданий (охотники/коробки HTML-арены).
	if (GS->bBossMode)
	{
		ProcessBossProjectiles(DeltaSeconds);
		return;
	}

	TArray<TWeakObjectPtr<AActor>> Keys;
	Projectiles.GetKeys(Keys);

	for (const TWeakObjectPtr<AActor>& Key : Keys)
	{
		FProjectileTrack* Track = Projectiles.Find(Key);
		if (!Track)
		{
			continue;
		}
		AActor* A = Key.Get();
		if (!IsValid(A))
		{
			Projectiles.Remove(Key);
			continue;
		}
		const int32 ShooterSlot = Track->ShooterSlot;
		const EEllicSide ShooterSide = GetSideOfSlot(ShooterSlot);
		const FVector Prev = Track->Prev;
		const FVector Now = A->GetActorLocation();
		const FVector Seg = Now - Prev;
		const float SegLen = Seg.Size();

		AEllicWanderer* TargetW = nullptr;
		AEllicGift* TargetG = nullptr;
		float BestT = 2.0f;
		float WorldT = 2.0f;

		for (AEllicWanderer* W : Wanderers)
		{
			if (!IsValid(W) || !W->IsAliveActive())
			{
				continue;
			}
			const EEllicSide OwnerSide = W->GetOwnerSide();
			if (OwnerSide != EEllicSide::None && OwnerSide == ShooterSide)
			{
				continue; // own mob cannot be destroyed by its owner
			}
			bool bHit = false;
			float T = 0.0f;
			EllicArenaStyle::SegmentSphere(Prev, Now, W->GetHitCenter(), W->GetHitRadius(), bHit, T);
			if (bHit && T < BestT)
			{
				BestT = T;
				TargetW = W;
				TargetG = nullptr;
			}
		}

		for (int32 gi = Gifts.Num() - 1; gi >= 0; --gi)
		{
			AEllicGift* G = Gifts[gi];
			if (!IsValid(G))
			{
				continue;
			}
			bool bHit = false;
			float T = 0.0f;
			EllicArenaStyle::SegmentSphere(Prev, Now, G->GetActorLocation(), G->GetHitRadius(), bHit, T);
			if (bHit && T < BestT)
			{
				BestT = T;
				TargetG = G;
				TargetW = nullptr;
			}
		}

		const bool bCrossedFloor = (Prev.Z > 0.0f && Now.Z <= 0.0f);
		const bool bFarBelowFloor = (Now.Z < -80.0f);
		if (bCrossedFloor)
		{
			WorldT = FMath::Clamp(Prev.Z / (Prev.Z - Now.Z), 0.0f, 1.0f);
		}
		else if (bFarBelowFloor)
		{
			WorldT = 0.0f;
		}
		if (WorldT < BestT)
		{
			TargetW = nullptr;
			TargetG = nullptr;
		}

		const FLinearColor TracerColor = EllicArena::SideColor(ShooterSide);
		if (TargetW || TargetG)
		{
			const FVector HitPoint = Prev + Seg * BestT;
			GS->MulticastTracer(Track->Start, HitPoint, TracerColor);
			if (TargetG)
			{
				KillGift(TargetG, HitPoint);
			}
			else if (TargetW)
			{
				KillWanderer(TargetW, ShooterSlot, HitPoint);
			}
			A->Destroy();
			Projectiles.Remove(Key);
			continue;
		}

		Track->Travel += SegLen;
		Track->Age += DeltaSeconds;
		const bool bTooFar = (Track->Travel >= EllicArenaConst::ProjectileMaxDistance);
		const bool bTooOld = (Track->Age >= EllicArenaConst::ProjectileMaxLifetime);
		if (bCrossedFloor || bFarBelowFloor || bTooFar || bTooOld)
		{
			FVector EndPoint = Now;
			if ((bCrossedFloor || bFarBelowFloor) && WorldT <= 1.0f)
			{
				EndPoint = Prev + Seg * WorldT;
			}
			GS->MulticastTracer(Track->Start, EndPoint, TracerColor);
			A->Destroy();
			Projectiles.Remove(Key);
			continue;
		}
		Track->Prev = Now;
	}
}

void AEllicArenaGameMode::ProcessBossProjectiles(float DeltaSeconds)
{
	// По умолчанию ничего не делаем; в Boss-режиме переопределено в AEllicBossGameMode.
}

void AEllicArenaGameMode::DebugSpawnTestShot(APlayerController* PC)
{
	AEllicArenaGameState* GS = GetArenaGS();
	UWorld* World = GetWorld();
	if (!GS || !World || GS->Phase != EEllicArenaPhase::Playing || !PC)
	{
		return;
	}
	const int32 Slot = FindSlot(PC);
	if (Slot < 0)
	{
		return;
	}
	APawn* P = PC->GetPawn();
	const FVector Start = (P ? P->GetActorLocation() : GS->GetSpawnLocation(Slot)) + FVector(0.0f, 0.0f, 110.0f);
	const EEllicSide ShooterSide = GetSideOfSlot(Slot);

	AActor* BestTarget = nullptr;
	FVector BestLoc = FVector::ZeroVector;
	float BestDist = TNumericLimits<float>::Max();
	for (AEllicWanderer* W : Wanderers)
	{
		if (!IsValid(W) || !W->IsAliveActive())
		{
			continue;
		}
		const EEllicSide OwnerSide = W->GetOwnerSide();
		if (OwnerSide != EEllicSide::None && OwnerSide == ShooterSide)
		{
			continue;
		}
		const FVector Loc = W->GetHitCenter();
		const float D = FVector::Dist(Loc, Start);
		if (D < BestDist)
		{
			BestDist = D;
			BestTarget = W;
			BestLoc = Loc;
		}
	}
	if (!BestTarget)
	{
		for (AEllicGift* G : Gifts)
		{
			if (!IsValid(G))
			{
				continue;
			}
			const FVector Loc = G->GetActorLocation();
			const float D = FVector::Dist(Loc, Start);
			if (D < BestDist)
			{
				BestDist = D;
				BestTarget = G;
				BestLoc = Loc;
			}
		}
	}
	if (!BestTarget)
	{
		return;
	}

	const FVector Dir = (BestLoc - Start).GetSafeNormal();
	const FVector SpawnLoc = Start + Dir * 160.0f;
	UClass* ProjClass = LoadClass<AActor>(nullptr, TEXT("/Game/VRTemplate/Blueprints/Projectile.Projectile_C"));
	if (!ProjClass)
	{
		return;
	}
	FActorSpawnParameters Params;
	Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
	Params.Owner = P ? static_cast<AActor*>(P) : static_cast<AActor*>(PC);
	Params.Instigator = P;
	AActor* Proj = World->SpawnActor<AActor>(ProjClass, SpawnLoc, Dir.Rotation(), Params);
	if (Proj)
	{
		if (P)
		{
			Proj->SetOwner(P);
		}
		Proj->SetInstigator(P);
		if (UProjectileMovementComponent* Move = Proj->FindComponentByClass<UProjectileMovementComponent>())
		{
			Move->InitialSpeed = 3200.0f;
			Move->MaxSpeed = 3200.0f;
			Move->Velocity = Dir * 3200.0f;
			Move->UpdateComponentVelocity();
			Move->Activate(true);
		}
		UE_LOG(LogTemp, Log, TEXT("EllicArena: test shot from slot %d towards %s (dist %.0f)"), Slot, *BestTarget->GetClass()->GetName(), BestDist);
	}
}

void AEllicArenaGameMode::UpdateServerAvatarPoses()
{
	// The legacy VRPawn blueprint tick on the client still calls its own
	// Server_UpdateHandTransforms RPC every frame, which overwrites Head_Rep/HandLeft_Rep on
	// the server with the blueprint's broken relative/world transform. Both that RPC and our
	// ServerUpdateLeftPose (which writes the GameState slot transforms) are processed at the
	// start of the world tick during network dispatch, so whoever arrived last won and the
	// avatar visibly flickered between two positions. Re-apply the authoritative replicated
	// slot transforms here, after network dispatch, every frame on the server.
	AEllicArenaGameState* GS = GetArenaGS();
	if (!GS)
	{
		return;
	}
	for (int32 Slot = 0; Slot < GetSlotCount(); ++Slot)
	{
		APlayerController* PC = GetSlotPC(Slot);
		APawn* Pawn = PC ? PC->GetPawn() : nullptr;
		if (!Pawn)
		{
			continue;
		}
		FTransform HandXf = FTransform::Identity;
		FTransform HeadXf = FTransform::Identity;
		bool bHasPose = false;
		if (GS->SlotLeftHandTransforms.Num() > Slot && GS->SlotHeadTransforms.Num() > Slot)
		{
			const FTransform& HeadT = GS->SlotHeadTransforms[Slot];
			if (HeadT.GetLocation().SizeSquared() > 1.0f)
			{
				HandXf = GS->SlotLeftHandTransforms[Slot];
				HeadXf = HeadT;
				bHasPose = true;
			}
		}
		AEllicArenaPlayerController::ApplyVRPawnAvatarPose(Pawn, false, HandXf, HeadXf, bHasPose);
	}
}

void AEllicArenaGameMode::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);
	if (GetWorld() && GetWorld()->GetNetDriver())
	{
		LanDiscovery.Serve(GetWorld()->URL.Port, GetLanCapacity() > 3);
	}
	UpdateServerAvatarPoses();
	AvatarConfigTimer += DeltaSeconds;
	if (AvatarConfigTimer >= 0.25f)
	{
		AvatarConfigTimer = 0.0f;
		ConfigureAllPlayerAvatars();
	}
	AEllicArenaGameState* GS = GetArenaGS();
	if (!GS)
	{
		return;
	}
	if (GS->Phase == EEllicArenaPhase::Playing)
	{
		GS->RemainingTime = FMath::Max(0.0f, GS->RemainingTime - DeltaSeconds);
		if (GS->RemainingTime <= 0.0f)
		{
			FinishMatch();
		}
	}
	UpdateServerSpectatorFly(DeltaSeconds);
	UpdateProjectiles(DeltaSeconds);
}
