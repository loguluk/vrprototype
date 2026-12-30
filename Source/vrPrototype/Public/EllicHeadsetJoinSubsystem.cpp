#include "EllicHeadsetJoinSubsystem.h"

#include "Blueprint/UserWidget.h"
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Camera/CameraComponent.h"
#include "Components/TextRenderComponent.h"
#include "Components/WidgetComponent.h"
#include "Engine/Engine.h"
#include "Engine/NetConnection.h"
#include "Engine/NetDriver.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "EllicArenaGameState.h"
#include "EllicArenaPlayerController.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/ConfigCacheIni.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/PlayerController.h"
#include "Misc/CommandLine.h"
#include "Online/OnlineSessionNames.h"
#include "OnlineSessionSettings.h"
#include "OnlineSubsystem.h"

namespace
{
	IOnlineSessionPtr HeadsetSessions()
	{
		IOnlineSubsystem* Online = IOnlineSubsystem::Get();
		return Online ? Online->GetSessionInterface() : nullptr;
	}
}

bool UEllicHeadsetJoinSubsystem::ShouldCreateSubsystem(UObject* Outer) const
{
#if PLATFORM_ANDROID
	return true;
#else
	return FParse::Param(FCommandLine::Get(), TEXT("EllicJoinYTest"));
#endif
}

void UEllicHeadsetJoinSubsystem::Initialize(FSubsystemCollectionBase& Collection)
{
	Super::Initialize(Collection);
	GConfig->GetString(TEXT("EllicNetwork"), TEXT("HeadsetId"), HeadsetId, GGameUserSettingsIni);
	if (HeadsetId.IsEmpty())
	{
		HeadsetId = FGuid::NewGuid().ToString(EGuidFormats::Digits);
		GConfig->SetString(TEXT("EllicNetwork"), TEXT("HeadsetId"), *HeadsetId, GGameUserSettingsIni);
		GConfig->Flush(false, GGameUserSettingsIni);
	}
	FParse::Value(FCommandLine::Get(), TEXT("EllicHeadsetId="), HeadsetId);
	GConfig->GetString(TEXT("EllicNetwork"), TEXT("LastServer"), CachedAddress, GGameUserSettingsIni);
	if (FParse::Param(FCommandLine::Get(), TEXT("EllicAutoJoin"))) JoinRetry.Request(FPlatformTime::Seconds());
	StatusText = TEXT("Y - join");
	StatusColor = FColor::White;
	StatusUntil = FPlatformTime::Seconds() + 60.0;
	if (GEngine)
	{
		NetworkFailureHandle = GEngine->OnNetworkFailure().AddWeakLambda(this,
			[this](UWorld* World, UNetDriver*, ENetworkFailure::Type, const FString& Error)
			{
				if (!bExplicitLeave && (World == GetWorld() || !World))
				{
					if (JoinState == EJoinState::Connected) JoinRetry.Request(FPlatformTime::Seconds());
					if (JoinState != EJoinState::Idle && JoinState != EJoinState::Returning) Fail(Error);
				}
			});
		TravelFailureHandle = GEngine->OnTravelFailure().AddWeakLambda(this,
			[this](UWorld* World, ETravelFailure::Type, const FString& Error)
			{
				if (!bExplicitLeave && (World == GetWorld() || !World) && JoinState != EJoinState::Idle && JoinState != EJoinState::Returning) Fail(Error);
			});
	}
}

void UEllicHeadsetJoinSubsystem::ClearSessionDelegates()
{
	if (IOnlineSessionPtr Sessions = HeadsetSessions())
	{
		Sessions->ClearOnFindSessionsCompleteDelegate_Handle(FindHandle);
		Sessions->ClearOnJoinSessionCompleteDelegate_Handle(JoinHandle);
		Sessions->ClearOnDestroySessionCompleteDelegate_Handle(DestroyHandle);
	}
	FindHandle.Reset(); JoinHandle.Reset(); DestroyHandle.Reset();
}

void UEllicHeadsetJoinSubsystem::Deinitialize()
{
	JoinRetry.Stop();
	ClearSessionDelegates();
	if (GEngine)
	{
		GEngine->OnNetworkFailure().Remove(NetworkFailureHandle);
		GEngine->OnTravelFailure().Remove(TravelFailureHandle);
	}
	if (StatusComponent.IsValid()) StatusComponent->DestroyComponent();
	Super::Deinitialize();
}

void UEllicHeadsetJoinSubsystem::CancelJoining()
{
	bExplicitLeave = true;
	JoinRetry.Stop();
	ClearSessionDelegates();
	Discovery.Close();
	JoinState = EJoinState::Idle;
}

void UEllicHeadsetJoinSubsystem::Tick(float DeltaTime)
{
	UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld()) return;
	APlayerController* PC = World->GetFirstPlayerController();

	const UNetDriver* Driver = World->GetNetDriver();
	AEllicArenaPlayerController* ArenaPC = Cast<AEllicArenaPlayerController>(PC);
	const AEllicArenaGameState* GS = World->GetGameState<AEllicArenaGameState>();
	const bool bBossWorld = World->GetMapName().Contains(TEXT("BossArena"));
	// Require placement ACK for the initial join, not on an already established connection:
	// starting the next round briefly clears bHeadsetReady while that same pawn is re-centred.
	const bool bPlacementAccepted = ArenaPC && (ArenaPC->bHeadsetReady || JoinState == EJoinState::Connected);
	const bool bConnected = World->GetNetMode() == NM_Client && Driver && Driver->ServerConnection
		&& Driver->ServerConnection->GetConnectionState() == USOCK_Open && ArenaPC && ArenaPC->GetPawn()
		&& ArenaPC->GetArenaSlot() >= 0 && GS && (!bBossWorld || (GS->bBossMode && bPlacementAccepted))
		&& ArenaPC->GetPawn()->GetClass()->GetName().Contains(TEXT("VRPawn"));
	if (bConnected)
	{
		const bool bWasRequested = JoinRetry.IsRequested();
		JoinRetry.Stop();
		if (JoinState != EJoinState::Connected)
		{
			const bool bShowGood = bWasRequested || JoinState == EJoinState::Traveling;
			ClearSessionDelegates();
			JoinState = EJoinState::Connected;
			Discovery.Close();
			if (!LastConnectAddress.IsEmpty())
			{
				CachedAddress = LastConnectAddress;
				GConfig->SetString(TEXT("EllicNetwork"), TEXT("LastServer"), *CachedAddress, GGameUserSettingsIni);
				GConfig->Flush(false, GGameUserSettingsIni);
			}
			if (bShowGood) ShowStatus(TEXT("good"), true); // Actual connection + possession, not just JoinSession.
		}
	}
	else if (JoinState == EJoinState::Connected)
	{
		if (!bExplicitLeave) JoinRetry.Request(FPlatformTime::Seconds());
		Fail(TEXT("Lost playable pawn; recovering"));
		return;
	}

	const double Now = FPlatformTime::Seconds();
	if (JoinState == EJoinState::Returning)
	{
		if (World->GetNetMode() != NM_Client && !World->GetNetDriver()) JoinState = EJoinState::Idle;
		else if (Now - AttemptStarted > 8.0)
		{
			UGameplayStatics::OpenLevel(this, FName(TEXT("/Game/levels/menu")));
			return;
		}
	}
	if (JoinState == EJoinState::Discovering)
	{
		if (Now - LastProbe >= 0.4) { Discovery.Probe(); LastProbe = Now; }
		FString Found; bool bBoss = false;
		while (Discovery.Receive(Found, bBoss))
		{
			if (bBoss) { TravelToServer(Found); return; }
			ArenaCandidate = Found;
		}
		if (Now - DiscoveryStarted >= 2.0)
		{
			Discovery.Close();
			if (!ArenaCandidate.IsEmpty()) { TravelToServer(ArenaCandidate); return; }
			if (!CachedAddress.IsEmpty() && AttemptCount % 2 == 0) { TravelToServer(CachedAddress); return; }
			FindServer();
		}
	}
	if (JoinState != EJoinState::Idle && JoinState != EJoinState::Connected
		&& JoinState != EJoinState::Returning && Now - AttemptStarted > (JoinState == EJoinState::Traveling ? 45.0 : 25.0))
	{
		Fail(TEXT("Join timed out; retrying automatically"));
		return; // CancelPending/HandleDisconnect may have invalidated the old controller/world.
	}
	if (!PC || !PC->IsLocalController()) return;

	// One edge arms the whole retry cycle. Holding/re-pressing Y never starts parallel attempts.
	const bool bY = PC->IsInputKeyDown(FKey(TEXT("PICOTouch_Left_Y_Click")))
		|| PC->IsInputKeyDown(FKey(TEXT("OculusTouch_Left_Y_Click"))) || PC->IsInputKeyDown(EKeys::Y);
	const bool bPressed = bY && !bPreviousY;
	bPreviousY = bY;
	if (bPressed && bConnected && GS && GS->bBossMode && Now - LastRecoveryPress > 2.0)
	{
		LastRecoveryPress = Now;
		ArenaPC->ServerRecoverHeadset();
		// Recentring is not a disconnect and must not arm a second join while possession is valid.
	}
	if (bPressed && JoinState != EJoinState::Connected && !bConnected)
	{
		if (!JoinRetry.IsRequested())
		{
			UE_LOG(LogTemp, Display, TEXT("EllicJoin: left Y - auto-join enabled until connected"));
		}
		JoinRetry.Request(FPlatformTime::Seconds());
		bExplicitLeave = false;
		if (World->GetNetMode() == NM_Client && JoinState == EJoinState::Idle)
		{
			JoinState = EJoinState::Traveling;
			Fail(TEXT("Leaving incomplete client world before retry"));
			return;
		}
	}
	if (JoinRetry.TryBegin(FPlatformTime::Seconds(), JoinState == EJoinState::Idle && World->GetNetMode() != NM_Client))
	{
		BeginAttempt();
	}

	LegacyUITimer -= DeltaTime;
	if (LegacyUITimer <= 0.0f)
	{
		LegacyUITimer = 0.25f;
		DisableLegacyJoinUI(PC);
	}
	UpdateStatusText(PC);
}

void UEllicHeadsetJoinSubsystem::BeginAttempt()
{
	if (JoinState != EJoinState::Idle) return;
	AttemptStarted = FPlatformTime::Seconds();
	++AttemptCount;
	JoinState = EJoinState::Destroying;
	StatusText = TEXT("joining...");
	StatusColor = FColor::Yellow;
	StatusUntil = AttemptStarted + 25.0;
	UE_LOG(LogTemp, Display, TEXT("EllicJoin: starting sequential LAN join attempt"));
	IOnlineSessionPtr Sessions = HeadsetSessions();
	if (!Sessions.IsValid())
	{
		Fail(TEXT("Online session interface unavailable"));
		return;
	}
	if (Sessions->GetNamedSession(NAME_GameSession))
	{
		DestroyHandle = Sessions->AddOnDestroySessionCompleteDelegate_Handle(
			FOnDestroySessionCompleteDelegate::CreateWeakLambda(this, [this](FName, bool bSuccess)
			{
				if (JoinState != EJoinState::Destroying) return;
				ClearSessionDelegates();
				if (bSuccess) BeginDiscovery(); else Fail(TEXT("Cannot leave previous session"));
			}));
		if (!Sessions->DestroySession(NAME_GameSession)) Fail(TEXT("Cannot destroy previous session"));
		return;
	}
	BeginDiscovery();
}

void UEllicHeadsetJoinSubsystem::BeginDiscovery()
{
	FString Explicit;
	if (FParse::Value(FCommandLine::Get(), TEXT("EllicServer="), Explicit) && !Explicit.IsEmpty())
	{
		TravelToServer(Explicit);
		return;
	}
	JoinState = EJoinState::Discovering;
	ArenaCandidate.Reset();
	DiscoveryStarted = FPlatformTime::Seconds();
	LastProbe = -1000.0;
	if (!Discovery.Open(false)) FindServer();
}

void UEllicHeadsetJoinSubsystem::TravelToServer(const FString& Address)
{
	APlayerController* PC = GetWorld() ? GetWorld()->GetFirstPlayerController() : nullptr;
	if (!PC) { Fail(TEXT("No local player controller")); return; }
	ClearSessionDelegates();
	Discovery.Close();
	LastConnectAddress = Address;
	JoinState = EJoinState::Traveling;
	AttemptStarted = FPlatformTime::Seconds();
	StatusText = TEXT("joining...");
	StatusColor = FColor::Yellow;
	StatusUntil = AttemptStarted + 45.0;
	UE_LOG(LogTemp, Display, TEXT("EllicJoin: travel to %s device=%s; waiting for VRPawn + slot + placement ACK"), *Address, *HeadsetId);
	PC->ClientTravel(Address + FString::Printf(TEXT("?EllicDevice=%s"), *HeadsetId), TRAVEL_Absolute);
}

void UEllicHeadsetJoinSubsystem::FindServer()
{
	IOnlineSessionPtr Sessions = HeadsetSessions();
	if (!Sessions.IsValid()) { Fail(TEXT("No online subsystem")); return; }
	JoinState = EJoinState::Finding;
	SessionSearch = MakeShared<FOnlineSessionSearch>();
	SessionSearch->MaxSearchResults = 20;
	SessionSearch->bIsLanQuery = true;
	FindHandle = Sessions->AddOnFindSessionsCompleteDelegate_Handle(
		FOnFindSessionsCompleteDelegate::CreateUObject(this, &UEllicHeadsetJoinSubsystem::OnFindComplete));
	if (!Sessions->FindSessions(0, SessionSearch.ToSharedRef())) Fail(TEXT("LAN search failed to start"));
}

void UEllicHeadsetJoinSubsystem::OnFindComplete(bool bSuccess)
{
	if (JoinState != EJoinState::Finding) return;
	ClearSessionDelegates();
	if (!bSuccess || !SessionSearch.IsValid() || SessionSearch->SearchResults.Num() == 0)
	{
		Fail(TEXT("No LAN server found"));
		return;
	}
	IOnlineSessionPtr Sessions = HeadsetSessions();
	if (!Sessions.IsValid()) { Fail(TEXT("No online subsystem")); return; }
	JoinState = EJoinState::Joining;
	JoinHandle = Sessions->AddOnJoinSessionCompleteDelegate_Handle(
		FOnJoinSessionCompleteDelegate::CreateUObject(this, &UEllicHeadsetJoinSubsystem::OnJoinComplete));
	int32 Chosen = INDEX_NONE;
	for (int32 i = 0; i < SessionSearch->SearchResults.Num(); ++i)
	{
		const FOnlineSessionSearchResult& Result = SessionSearch->SearchResults[i];
		FString Mode;
		Result.Session.SessionSettings.Get(FName(TEXT("ELLIC_MODE")), Mode);
		if (!Result.IsValid() || Result.Session.NumOpenPublicConnections <= 0) continue;
		if (Chosen < 0) Chosen = i;
		if (Mode == TEXT("Boss")) { Chosen = i; break; }
	}
	if (Chosen < 0) { Fail(TEXT("No available ELLIC server")); return; }
	if (!Sessions->JoinSession(0, NAME_GameSession, SessionSearch->SearchResults[Chosen]))
	{
		Fail(TEXT("JoinSession failed to start"));
	}
}

void UEllicHeadsetJoinSubsystem::OnJoinComplete(FName Name, EOnJoinSessionCompleteResult::Type Result)
{
	if (JoinState != EJoinState::Joining) return;
	ClearSessionDelegates();
	IOnlineSessionPtr Sessions = HeadsetSessions();
	FString Address;
	if (Result != EOnJoinSessionCompleteResult::Success || !Sessions.IsValid()
		|| !Sessions->GetResolvedConnectString(Name, Address) || Address.IsEmpty())
	{
		Fail(TEXT("JoinSession failed"));
		return;
	}
	TravelToServer(Address);
}

void UEllicHeadsetJoinSubsystem::Fail(const FString& Reason)
{
	if (JoinState == EJoinState::Idle || JoinState == EJoinState::Returning) return;
	const bool bWasSearching = JoinState == EJoinState::Finding;
	const bool bWasTraveling = JoinState == EJoinState::Traveling || JoinState == EJoinState::Connected;
	ClearSessionDelegates();
	JoinState = EJoinState::Idle;
	Discovery.Close();
	JoinRetry.Failed(FPlatformTime::Seconds());
	if (bWasTraveling && GEngine && GetWorld())
	{
		UWorld* World = GetWorld();
		GEngine->CancelPending(World);
		// A loaded client map without possession is not a successful join. Return to the
		// local menu so the persistent GameInstance can retry instead of getting stuck.
		if (World->GetNetMode() == NM_Client && World->GetNetDriver())
		{
			JoinState = EJoinState::Returning;
			AttemptStarted = FPlatformTime::Seconds();
			GEngine->HandleDisconnect(World, World->GetNetDriver());
		}
	}
	if (bWasSearching)
	{
		if (IOnlineSessionPtr Sessions = HeadsetSessions()) Sessions->CancelFindSessions();
	}
	UE_LOG(LogTemp, Warning, TEXT("EllicJoin: bad - %s"), *Reason);
	ShowStatus(TEXT("bad\n") + Reason.Left(90), false);
	if (JoinRetry.IsRequested())
	{
		UE_LOG(LogTemp, Display, TEXT("EllicJoin: automatic retry in %.1f seconds"), FEllicJoinRetry::RetryDelaySeconds);
	}
}

void UEllicHeadsetJoinSubsystem::ShowStatus(const FString& Text, bool bSuccess)
{
	StatusText = Text;
	StatusColor = bSuccess ? FColor::Green : FColor::Red;
	const float Duration = bSuccess ? 1.0f : 8.0f;
	StatusUntil = FPlatformTime::Seconds() + Duration;
	UE_LOG(LogTemp, Display, TEXT("EllicJoin: %s"), *Text);
	if (GEngine) GEngine->AddOnScreenDebugMessage(0xE111C, Duration, StatusColor, Text);
}

void UEllicHeadsetJoinSubsystem::UpdateStatusText(APlayerController* PC)
{
	const bool bVisible = FPlatformTime::Seconds() < StatusUntil;
	if (!bVisible)
	{
		if (StatusComponent.IsValid())
		{
			StatusComponent->DestroyComponent();
			StatusComponent.Reset();
		}
		if (!StatusText.IsEmpty())
		{
			if (GEngine) GEngine->RemoveOnScreenDebugMessage(0xE111C);
			StatusText.Reset();
		}
		return;
	}
	APawn* Pawn = PC->GetPawn();
	if (!Pawn) return;
	if (StatusComponent.IsValid() && StatusComponent->GetOwner() != Pawn)
	{
		StatusComponent->DestroyComponent();
		StatusComponent.Reset();
	}
	if (!StatusComponent.IsValid() && bVisible)
	{
		UCameraComponent* Camera = Pawn->FindComponentByClass<UCameraComponent>();
		if (!Camera) return;
		UTextRenderComponent* Text = NewObject<UTextRenderComponent>(Pawn, TEXT("EllicJoinStatus"));
		Text->SetupAttachment(Camera);
		Text->SetRelativeLocationAndRotation(FVector(120.0f, 0.0f, -8.0f), FRotator(0.0f, 180.0f, 0.0f));
		Text->SetHorizontalAlignment(EHTA_Center);
		Text->SetVerticalAlignment(EVRTA_TextCenter);
		Text->SetWorldSize(10.0f);
		Text->SetCollisionEnabled(ECollisionEnabled::NoCollision);
		Text->SetCastShadow(false);
		Text->RegisterComponent();
		StatusComponent = Text;
	}
	if (UTextRenderComponent* Text = StatusComponent.Get())
	{
		Text->SetVisibility(bVisible);
		Text->SetText(FText::FromString(StatusText));
		Text->SetTextRenderColor(StatusColor);
	}
}

void UEllicHeadsetJoinSubsystem::DisableLegacyJoinUI(APlayerController* PC)
{
	// The old Menu actor ray-clicks WidgetMenu every frame while the trigger is held.
	// Disable only that menu, not VRPawn tracking/locomotion or the new arena HUD.
	for (TActorIterator<AActor> It(GetWorld()); It; ++It)
	{
		AActor* Actor = *It;
		if (Actor->GetClass()->GetPathName().StartsWith(TEXT("/Game/VRTemplate/Blueprints/Menu.")))
		{
			Actor->DisableInput(PC);
			Actor->SetActorTickEnabled(false);
			Actor->SetActorHiddenInGame(true);
			Actor->SetActorEnableCollision(false);
		}
	}
	TArray<UUserWidget*> Widgets;
	UWidgetBlueprintLibrary::GetAllWidgetsOfClass(this, Widgets, UUserWidget::StaticClass(), false);
	for (UUserWidget* Widget : Widgets)
	{
		const FString Name = Widget->GetClass()->GetName();
		if (Name == TEXT("WidgetMenu_C") || Name == TEXT("menupc_C"))
		{
			Widget->CancelLatentActions();
			Widget->SetIsEnabled(false);
			Widget->SetVisibility(ESlateVisibility::Collapsed);
		}
	}
}
