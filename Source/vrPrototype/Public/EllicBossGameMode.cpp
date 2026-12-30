#include "EllicBossGameMode.h"

#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "EllicArenaGameState.h"
#include "EllicArenaPlayerController.h"
#include "EllicArenaStyle.h"
#include "EllicArenaTypes.h"
#include "GameFramework/GameSession.h"
#include "GameFramework/PlayerController.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformProcess.h"
#include "Http.h"
#include "Misc/CommandLine.h"
#include "Misc/Paths.h"
#include "Serialization/JsonReader.h"
#include "Serialization/JsonSerializer.h"
#include "UObject/UnrealType.h"
#include "Kismet/GameplayStatics.h"
#include "GameFramework/PlayerState.h"

namespace
{
	constexpr float PoseSendInterval = 0.05f;     // 20 Гц
	constexpr float StatePollInterval = 0.5f;
}

// ---------------------------------------------------------------------------
// AEllicBossGameMode
// ---------------------------------------------------------------------------
AEllicBossGameMode::AEllicBossGameMode()
{
	PrimaryActorTick.bCanEverTick = true;
	PrimaryActorTick.bStartWithTickEnabled = true;
}

void AEllicBossGameMode::TeleportPilotToCenter()
{
	for (int32 Slot = 0; Slot < Pilots.Num(); ++Slot) PlacePilot(Slot);
}

APlayerController* AEllicBossGameMode::GetSlotPC(int32 Slot) const
{
	return Pilots.IsValidIndex(Slot) && IsValid(Pilots[Slot]) ? Pilots[Slot].Get() : nullptr;
}

int32 AEllicBossGameMode::FindSlot(const APlayerController* PC) const
{
	for (int32 i = 0; i < Pilots.Num(); ++i) if (Pilots[i] == PC) return i;
	return INDEX_NONE;
}

FString AEllicBossGameMode::InitNewPlayer(APlayerController* PC, const FUniqueNetIdRepl& UniqueId, const FString& Options, const FString& Portal)
{
	FString Error = Super::InitNewPlayer(PC, UniqueId, Options, Portal);
	if (AEllicArenaPlayerController* APC = Cast<AEllicArenaPlayerController>(PC))
	{
		FString Id = UGameplayStatics::ParseOption(Options, TEXT("EllicDevice"));
		if (Id.IsEmpty() || Id.Len() > 64 || !Id.GetCharArray().ContainsByPredicate([](TCHAR C) { return FChar::IsAlnum(C); }))
			Id = FGuid::NewGuid().ToString(EGuidFormats::Digits);
		for (TCHAR C : Id) if (!FChar::IsAlnum(C) && C != TEXT('-') && C != TEXT('_')) { Id = FGuid::NewGuid().ToString(EGuidFormats::Digits); break; }
		APC->HeadsetDeviceId = Id;
	}
	return Error;
}

void AEllicBossGameMode::PostLogin(APlayerController* NewPlayer)
{
	if (!NewPlayer) return;
	if (!NewPlayer->GetNetConnection()) { AEllicArenaGameMode::PostLogin(NewPlayer); return; }
	// Do not call the two-player arena's PostLogin: it kicks a third player and resets everybody.
	AGameModeBase::PostLogin(NewPlayer);
	AEllicArenaPlayerController* APC = Cast<AEllicArenaPlayerController>(NewPlayer);
	if (!APC) return;
	const FString Id = APC->HeadsetDeviceId.IsEmpty() ? FGuid::NewGuid().ToString(EGuidFormats::Digits) : APC->HeadsetDeviceId;
	APC->HeadsetDeviceId = Id;
	int32* Existing = DeviceSlots.Find(Id);
	const int32 Slot = Existing ? *Existing : Pilots.Num();
	if (!Existing)
	{
		DeviceSlots.Add(Id, Slot);
		Pilots.Add(nullptr);
		PilotDeviceIds.Add(Id);
	}
	if (APlayerController* Previous = GetSlotPC(Slot))
	{
		if (Previous != NewPlayer && GameSession) GameSession->KickPlayer(Previous, FText::FromString(TEXT("Повторное подключение этого шлема")));
	}
	Pilots[Slot] = NewPlayer;
	APC->SetArenaSlot(Slot);
	if (APC->PlayerState) APC->PlayerState->SetPlayerId(Slot + 1);
	APC->bHeadsetReady = false;
	if (AEllicArenaGameState* GS = GetArenaGS())
	{
		GS->bBossMode = true;
		GS->Phase = EEllicArenaPhase::Playing;
		GS->RemainingTime = 99999.0f;
		GS->SlotLeftHandTransforms.SetNum(Pilots.Num());
		GS->SlotHeadTransforms.SetNum(Pilots.Num());
		GS->BossHeadsets.SetNumZeroed(Pilots.Num());
		GS->BossHeadsets[Slot] = true;
		GS->ForceNetUpdate();
	}
	UE_LOG(LogTemp, Display, TEXT("EllicBoss: headset #%d joined device=%s; no one-pilot restriction"), Slot + 1, *Id);
	// AGameModeBase::PostLogin already dispatches HandleStartingNewPlayer, before our
	// roster assignment above. Place again now that possession AND slot are established.
	PlacePilot(Slot);
}

void AEllicBossGameMode::HandleStartingNewPlayer_Implementation(APlayerController* NewPlayer)
{
	Super::HandleStartingNewPlayer_Implementation(NewPlayer);
	if (NewPlayer && NewPlayer->GetNetConnection())
	{
		if (!NewPlayer->GetPawn())
		{
			RestartPlayerAtTransform(NewPlayer, FTransform(EllicArenaConst::DefaultCenter()));
		}
		PlacePilot(FindSlot(NewPlayer));
	}
}

void AEllicBossGameMode::PlacePilot(int32 Slot)
{
	AEllicArenaPlayerController* PC = Cast<AEllicArenaPlayerController>(GetSlotPC(Slot));
	if (!PC || !PC->GetPawn()) return;
	const AEllicArenaGameState* GS = GetArenaGS();
	const FVector Center = GS ? GS->ArenaCenter : EllicArenaConst::DefaultCenter();
	const float Angle = static_cast<float>(Slot) * 2.399963f;
	const float Radius = Slot == 0 ? 0.0f : FMath::Min(650.0f, 210.0f * FMath::Sqrt(static_cast<float>(Slot)));
	const FVector Floor = Center + FVector(FMath::Cos(Angle) * Radius, FMath::Sin(Angle) * Radius, 0.0f);
	PC->bHeadsetReady = false;
	PC->GetPawn()->SetActorLocation(Floor, false, nullptr, ETeleportType::TeleportPhysics);
	PC->GetPawn()->SetReplicates(true);
	PC->GetPawn()->SetReplicateMovement(true);
	PC->ClientPlaceBossPawn(Floor);
	UE_LOG(LogTemp, Display, TEXT("EllicBoss: placing headset #%d at arena floor %.0f,%.0f"), Slot + 1, Floor.X, Floor.Y);
}

void AEllicBossGameMode::RecoverHeadset(APlayerController* PC)
{
	PlacePilot(FindSlot(PC));
}

void AEllicBossGameMode::Logout(AController* Exiting)
{
	const int32 Slot = FindSlot(Cast<APlayerController>(Exiting));
	if (Slot >= 0)
	{
		SendPilotPose(Slot, 16.0f, 12.0f, 0.0f, false, false);
		Pilots[Slot] = nullptr;
		if (AEllicArenaGameState* GS = GetArenaGS())
		{
			if (GS->BossHeadsets.IsValidIndex(Slot)) GS->BossHeadsets[Slot] = false;
			GS->ForceNetUpdate();
		}
		UE_LOG(LogTemp, Display, TEXT("EllicBoss: headset #%d disconnected; other players are not reset"), Slot + 1);
	}
	AGameModeBase::Logout(Exiting);
}

void AEllicBossGameMode::BeginPlay()
{
	Super::BeginPlay();

	if (GetNetMode() == NM_Client)
	{
		return;
	}

	// Старый GameMode в BeginPlay ставит WaitingForPlayers; для Boss-режима сразу играем.
	if (AEllicArenaGameState* GS = GetArenaGS())
	{
		GS->bBossMode = true;
		GS->ArenaCenter = EllicArenaConst::DefaultCenter();
		GS->Phase = EEllicArenaPhase::Playing;
		GS->RemainingTime = 99999.0f;
		GS->bSlot0Connected = GetSlotPC(0) != nullptr;
		GS->bSlot1Connected = GetSlotPC(1) != nullptr;
		GS->ForceNetUpdate();
	}

	// В Boss-режиме старый робот-аватар ELLIC меньше: 1.4 м * 0.72 ≈ 1.0 м.
	AEllicArenaPlayerController::SetBossRobotScale(0.72f);

	// Реплицируемые припасы и модели охотников: строятся на ПК-сервере и приходят в шлем-клиент.
	if (GetWorld() && !BossVisuals)
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		BossVisuals = GetWorld()->SpawnActor<AEllicBossVisuals>(AEllicBossVisuals::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, Params);
		if (BossVisuals)
		{
			BossVisuals->SetReplicates(true);
		}
	}

	bNoBrowser = FParse::Param(FCommandLine::Get(), TEXT("BossNoBrowser"));
	// Сервер BossMode и Unreal-хост — на ПК. Для сетевого клиента/шлема можно указать -BossServer=IP:порт.
	FString ServerArg;
	if (FParse::Value(FCommandLine::Get(), TEXT("BossServer="), ServerArg) && !ServerArg.IsEmpty())
	{
		ServerArg.TrimStartAndEndInline();
		if (!ServerArg.Contains(TEXT("://")))
		{
			ServerArg = TEXT("http://") + ServerArg;
		}
		while (ServerArg.EndsWith(TEXT("/")))
		{
			ServerArg.LeftChopInline(1);
		}
		BossServerBase = ServerArg;
	}
	StartBossWebServer();
	UE_LOG(LogTemp, Display, TEXT("EllicBoss: Unreal Boss server started on copy of old round VR map; server=%s (PC+Unreal host, headset/phones are clients), hall=%s, noBrowser=%d"), *BossServerBase, *HallUrl(), bNoBrowser ? 1 : 0);
}

void AEllicBossGameMode::StartBossWebServer()
{
	if (GetNetMode() == NM_Client)
	{
		return;
	}

	const bool bLocalServer = BossServerBase.Contains(TEXT("127.0.0.1")) || BossServerBase.Contains(TEXT("localhost"));
#if PLATFORM_WINDOWS
	if (!bLocalServer)
	{
		UE_LOG(LogTemp, Display, TEXT("EllicBoss: using BossMode web server on PC/Unreal host %s (this process is a client, server.py is not started locally)"), *BossServerBase);
		return;
	}
	// ProcessRequest is ASYNCHRONOUS: checking GetResponse immediately always used to start
	// another Python process when returning to the menu and launching the server again.
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Check = FHttpModule::Get().CreateRequest();
	Check->SetURL(HallCheckUrl());
	Check->SetVerb(TEXT("GET"));
	Check->SetTimeout(1.5f);
	Check->OnProcessRequestComplete().BindWeakLambda(this, [this](FHttpRequestPtr, FHttpResponsePtr Response, bool bOk)
	{
		if (bOk && Response.IsValid() && Response->GetResponseCode() == 200)
		{
			UE_LOG(LogTemp, Display, TEXT("EllicBoss: BossMode web server already running on PC at %s"), *BossServerBase);
			return;
		}
		LaunchLocalBossWebServer();
	});
	if (!Check->ProcessRequest()) LaunchLocalBossWebServer();
#else
	UE_LOG(LogTemp, Display, TEXT("EllicBoss: this device is a client only; BossMode server runs on PC (%s)."), *BossServerBase);
#endif
}

void AEllicBossGameMode::LaunchLocalBossWebServer()
{
#if PLATFORM_WINDOWS
	// Ищем BossMode/server.py рядом с проектом (редактор) или рядом с собранным exe (Windows/BossMode).
	TArray<FString> Candidates;
	Candidates.Add(FPaths::ProjectDir() / TEXT("BossMode/server.py"));
	Candidates.Add(FPaths::LaunchDir() / TEXT("BossMode/server.py"));
	Candidates.Add(FPaths::ProjectDir() / TEXT("../BossMode/server.py"));
	Candidates.Add(FPaths::ProjectDir() / TEXT("../../BossMode/server.py"));
	Candidates.Add(FPaths::ProjectDir() / TEXT("../../../BossMode/server.py"));
	FString ScriptPath;
	for (const FString& Candidate : Candidates)
	{
		FString Full = FPaths::ConvertRelativePathToFull(Candidate);
		FPaths::CollapseRelativeDirectories(Full);
		if (FPaths::FileExists(Full))
		{
			ScriptPath = Full;
			break;
		}
	}
	if (ScriptPath.IsEmpty())
	{
		UE_LOG(LogTemp, Warning, TEXT("EllicBoss: BossMode/server.py not found near project/exe on PC; HTML part not started. Start it manually on the PC: python BossMode/server.py --port 8080"));
		return;
	}

	const FString ScriptDir = FPaths::GetPath(ScriptPath);
	FString CmdExe = FPlatformMisc::GetEnvironmentVariable(TEXT("ComSpec"));
	if (CmdExe.IsEmpty())
	{
		CmdExe = TEXT("C:\\Windows\\System32\\cmd.exe");
	}
	// pythonw без консольного окна (не мешает окну пилота и не создаёт лишний терминал).
	// Это делает только ПК-хост (Windows + Unreal); шлем/телефон сервер не запускают.
	const FString Args = FString::Printf(TEXT("/c pythonw \"%s\" --port 8080"), *ScriptPath);
	uint32 ProcessId = 0;
	FProcHandle Proc = FPlatformProcess::CreateProc(*CmdExe, *Args, true, true, true, &ProcessId, 0, *ScriptDir, nullptr, nullptr);
	if (Proc.IsValid())
	{
		FPlatformProcess::CloseProc(Proc);
		UE_LOG(LogTemp, Display, TEXT("EllicBoss: spawned BossMode web server on PC (pid=%u, script=%s)"), ProcessId, *ScriptPath);
	}
	else
	{
		UE_LOG(LogTemp, Warning, TEXT("EllicBoss: failed to spawn BossMode server on PC. Start manually: python \"%s\" --port 8080"), *ScriptPath);
	}
#else
	// Android/Pico и прочие клиенты не поднимают сервер: сервер и Unreal-хост — на ПК.
	UE_LOG(LogTemp, Display, TEXT("EllicBoss: this device is a client only; BossMode server and Unreal host run on PC (%s). Headset never hosts the server."), *BossServerBase);
#endif
}

void AEllicBossGameMode::SendPilotPose(int32 Slot, float GridX, float GridY, float Yaw, bool bFire, bool bConnected)
{
	if (!PilotDeviceIds.IsValidIndex(Slot) || (bConnected && PoseSlotsInFlight.Contains(Slot)))
	{
		return;
	}
	FString BodyField;
	// Use the actual robot mesh bounds, not the camera/controller or cabin, for driving over boxes.
	if (APawn* Pawn = GetSlotPC(Slot) ? GetSlotPC(Slot)->GetPawn() : nullptr)
	{
		TInlineComponentArray<UStaticMeshComponent*> Meshes(Pawn);
		for (UStaticMeshComponent* Mesh : Meshes)
		{
			const UStaticMesh* Asset = Mesh->GetStaticMesh();
			if (Asset && (Mesh->GetFName() == FName(TEXT("Head_Rep")) || Asset->GetPathName().Contains(TEXT("kaino_mech"))))
			{
				const FBox B = Mesh->Bounds.GetBox();
				const AEllicArenaGameState* GS = GetArenaGS();
				const FVector C = GS ? GS->ArenaCenter : EllicArenaConst::DefaultCenter();
				const FVector BodyMin = (B.Min - C) / 100.0f + FVector(16.0f, 12.0f, 0.0f);
				const FVector BodyMax = (B.Max - C) / 100.0f + FVector(16.0f, 12.0f, 0.0f);
				// A teleport can briefly leave an old render bound behind; omit it, not the pose.
				if (!BodyMin.ContainsNaN() && !BodyMax.ContainsNaN()
					&& BodyMax.X - BodyMin.X >= 0.01f && BodyMax.X - BodyMin.X <= 4.0f
					&& BodyMax.Y - BodyMin.Y >= 0.01f && BodyMax.Y - BodyMin.Y <= 4.0f
					&& FMath::Abs(BodyMin.X - GridX) <= 3.0f && FMath::Abs(BodyMax.X - GridX) <= 3.0f
					&& FMath::Abs(BodyMin.Y - GridY) <= 3.0f && FMath::Abs(BodyMax.Y - GridY) <= 3.0f)
				{
					BodyField = FString::Printf(TEXT(",\"body_bounds\":[%.3f,%.3f,%.3f,%.3f]"),
						BodyMin.X, BodyMin.Y, BodyMax.X, BodyMax.Y);
				}
				break;
			}
		}
	}
	const FString Payload = FString::Printf(
		TEXT("{\"headset_id\":\"%s\",\"headset_number\":%d,\"connected\":%s,\"x\":%.3f,\"y\":%.3f,\"yaw\":%.2f,\"fire\":%s,\"source\":\"unreal\"%s}"),
		*PilotDeviceIds[Slot], Slot + 1, bConnected ? TEXT("true") : TEXT("false"),
		GridX, GridY, Yaw, bFire ? TEXT("true") : TEXT("false"), *BodyField);
	if (!bLoggedFirstPose)
	{
		bLoggedFirstPose = true;
		UE_LOG(LogTemp, Display, TEXT("EllicBoss: sending first pose of headset pilot (old VRPawn) %s"), *Payload);
	}

	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Req = FHttpModule::Get().CreateRequest();
	Req->SetURL(PoseUrl());
	Req->SetVerb(TEXT("POST"));
	Req->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
	Req->SetContentAsString(Payload);
	Req->SetTimeout(1.5f);
	PoseSlotsInFlight.Add(Slot);
	Req->OnProcessRequestComplete().BindWeakLambda(this, [this, Slot](FHttpRequestPtr, FHttpResponsePtr Response, bool bOk)
	{
		PoseSlotsInFlight.Remove(Slot);
		const bool bGood = bOk && Response.IsValid() && Response->GetResponseCode() >= 200 && Response->GetResponseCode() < 300;
		if (!bGood && !bLoggedBridgeFailure)
		{
			bLoggedBridgeFailure = true;
			UE_LOG(LogTemp, Warning, TEXT("EllicBoss: POST /api/pilot/pose failed (code=%d). HTML-сервер BossMode на ПК (%s) ещё не готов или недоступен."),
				Response.IsValid() ? Response->GetResponseCode() : 0, *BossServerBase);
		}
		else if (bGood && bLoggedBridgeFailure)
		{
			bLoggedBridgeFailure = false;
			UE_LOG(LogTemp, Display, TEXT("EllicBoss: pilot pose bridge connected"));
		}
	});
	if (!Req->ProcessRequest()) PoseSlotsInFlight.Remove(Slot);
}

void AEllicBossGameMode::OpenHall() const
{
	FPlatformProcess::LaunchURL(*HallUrl(), nullptr, nullptr);
}

void AEllicBossGameMode::SendControlAction(const FString& Action)
{
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Req = FHttpModule::Get().CreateRequest();
	Req->SetURL(BossServerBase + TEXT("/api/unreal/control"));
	Req->SetVerb(TEXT("POST"));
	Req->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
	Req->SetContentAsString(FString::Printf(TEXT("{\"type\":\"%s\"}"), *Action));
	Req->SetTimeout(2.0f);
	Req->OnProcessRequestComplete().BindWeakLambda(this, [this](FHttpRequestPtr, FHttpResponsePtr Response, bool bOk)
	{
		TSharedPtr<FJsonObject> Root;
		if (bOk && Response.IsValid() && FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(Response->GetContentAsString()), Root) && Root.IsValid())
		{
			bool bSuccess = false;
			Root->TryGetBoolField(TEXT("ok"), bSuccess);
			if (!bSuccess)
			{
				FString Error;
				Root->TryGetStringField(TEXT("error"), Error);
				if (GEngine) GEngine->AddOnScreenDebugMessage(0xB0555, 6.0f, FColor::Red, Error);
			}
		}
		else if (GEngine)
		{
			GEngine->AddOnScreenDebugMessage(0xB0555, 6.0f, FColor::Red, TEXT("Нет связи с BossMode. Откройте панель зала."));
		}
		StateTimer = StatePollInterval;
	});
	Req->ProcessRequest();
}

void AEllicBossGameMode::SendPilotShot(int32 Slot, const FString& HitKind, const FString& HunterPid, int32 BoxIndex, const FVector& Start, const FVector& End)
{
	if (!PilotDeviceIds.IsValidIndex(Slot) || ShotInFlight >= 128)
	{
		return;
	}
	AEllicArenaGameState* GS = GetArenaGS();
	if (!GS)
	{
		return;
	}
	// Координаты сетки HTML: центр арены = (16, 12), 1 м = 100 см.
	const FVector C = GS->ArenaCenter;
	const float X1 = (Start.X - C.X) / 100.0f + 16.0f;
	const float Y1 = (Start.Y - C.Y) / 100.0f + 12.0f;
	const float X2 = (End.X - C.X) / 100.0f + 16.0f;
	const float Y2 = (End.Y - C.Y) / 100.0f + 12.0f;
	const FString SafePid = HunterPid.Replace(TEXT("\""), TEXT("")).Replace(TEXT("\\"), TEXT(""));
	const FString PidField = SafePid.IsEmpty() ? FString() : FString::Printf(TEXT(",\"pid\":\"%s\""), *SafePid);
	const FString Payload = FString::Printf(
		TEXT("{\"headset_id\":\"%s\",\"hit\":\"%s\"%s,\"box\":%d,\"x1\":%.2f,\"y1\":%.2f,\"x2\":%.2f,\"y2\":%.2f}"),
		*PilotDeviceIds[Slot], *HitKind, *PidField, BoxIndex, X1, Y1, X2, Y2);
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Req = FHttpModule::Get().CreateRequest();
	Req->SetURL(ShotUrl());
	Req->SetVerb(TEXT("POST"));
	Req->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
	Req->SetContentAsString(Payload);
	Req->SetTimeout(1.2f);
	++ShotInFlight;
	Req->OnProcessRequestComplete().BindWeakLambda(this, [this](FHttpRequestPtr, FHttpResponsePtr, bool)
	{
		ShotInFlight = FMath::Max(0, ShotInFlight - 1);
	});
	Req->ProcessRequest();
}

void AEllicBossGameMode::ProcessBossProjectiles(float DeltaSeconds)
{
	UWorld* World = GetWorld();
	AEllicArenaGameState* GS = GetArenaGS();
	if (!World || !GS)
	{
		return;
	}
	const FVector Center = GS->ArenaCenter;
	const FLinearColor TracerColor(0.22f, 0.74f, 0.97f, 1.0f);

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
		const int32 Slot = Track->ShooterSlot;
		if (!GetSlotPC(Slot))
		{
			A->Destroy();
			Projectiles.Remove(Key);
			continue;
		}
		LastPilotBalls.Add(Slot, Elapsed);
		// Магазин пилота ведёт HTML-сервер: при пустом магазине «шарик» не тратит патрон и не попадает.
		const int32* Magazine = PilotMagazines.Find(Slot);
		if (LastPhase != TEXT("playing") || !Magazine || *Magazine <= 0)
		{
			A->Destroy();
			Projectiles.Remove(Key);
			continue;
		}

		const FVector Prev = Track->Prev;
		const FVector Now = A->GetActorLocation();
		const FVector Seg = Now - Prev;
		const float SegLen = Seg.Size();

		FString HitKind = TEXT("miss");
		FString HitPid;
		int32 HitBox = -1;
		float BestT = 2.0f;

		// Охотники (модели SK_ISO_Mech из HTML-состояния, смещения от центра арены в см).
		if (BossVisuals)
		{
			for (const FBossHunterVis& H : BossVisuals->GetHunters())
			{
				if (!H.bAlive)
				{
					continue;
				}
				const FVector Target = Center + H.Rel + FVector(0.0f, 0.0f, 55.0f);
				bool bHit = false;
				float T = 0.0f;
				EllicArenaStyle::SegmentSphere(Prev, Now, Target, 70.0f, bHit, T);
				if (bHit && T < BestT)
				{
					BestT = T;
					HitKind = TEXT("hunter");
					HitPid = H.Pid;
					HitBox = -1;
				}
			}
		}
		// Коробки экипажа (индекс совпадает с map.boxes в HTML).
		for (int32 bi = 0; bi < PendingSupplyBoxes.Num(); ++bi)
		{
			if (PendingSupplyAvailable.IsValidIndex(bi) && PendingSupplyAvailable[bi] == 0)
			{
				continue; // Collected ammunition is not a projectile target until it respawns.
			}
			const FVector Target = Center + PendingSupplyBoxes[bi] + FVector(0.0f, 0.0f, 50.0f);
			bool bHit = false;
			float T = 0.0f;
			EllicArenaStyle::SegmentSphere(Prev, Now, Target, 60.0f, bHit, T);
			if (bHit && T < BestT)
			{
				BestT = T;
				HitKind = TEXT("box");
				HitPid.Reset();
				HitBox = bi;
			}
		}

		// Пол / провал под пол / дистанция / время жизни.
		float WorldT = 2.0f;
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
			HitKind = TEXT("miss");
			HitPid.Reset();
			HitBox = -1;
		}

		Track->Travel += SegLen;
		Track->Age += DeltaSeconds;
		const bool bTooFar = Track->Travel >= EllicArenaConst::ProjectileMaxDistance;
		const bool bTooOld = Track->Age >= EllicArenaConst::ProjectileMaxLifetime;
		if (HitKind != TEXT("miss") || bCrossedFloor || bFarBelowFloor || bTooFar || bTooOld)
		{
			FVector EndPoint = Now;
			if (HitKind != TEXT("miss"))
			{
				EndPoint = Prev + Seg * BestT;
			}
			else if ((bCrossedFloor || bFarBelowFloor) && WorldT <= 1.0f)
			{
				EndPoint = Prev + Seg * WorldT;
			}
			// Трассировка выстрела видна в шлеме (и на ПК-сервере), а патрон/попадание считает HTML.
			GS->MulticastTracer(Track->Start, EndPoint, TracerColor);
			SendPilotShot(Slot, HitKind, HitPid, HitBox, Track->Start, EndPoint);
			A->Destroy();
			Projectiles.Remove(Key);
			continue;
		}
		Track->Prev = Now;
	}
}

void AEllicBossGameMode::RequestBossState()
{
	if (StateInFlight >= 2)
	{
		return;
	}
	const int32 Seq = ++StateReqSeq;
	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Req = FHttpModule::Get().CreateRequest();
	Req->SetURL(StateUrl());
	Req->SetVerb(TEXT("GET"));
	Req->SetTimeout(1.5f);
	++StateInFlight;
	Req->OnProcessRequestComplete().BindWeakLambda(this, [this, Seq](FHttpRequestPtr, FHttpResponsePtr Response, bool bOk)
	{
		StateInFlight = FMath::Max(0, StateInFlight - 1);
		// Ответы могут прийти не по порядку: старый снимок (например, ещё lobby) не должен
		// перезаписывать более свежий (playing) и вызывать ложный сброс пилота в центр.
		if (Seq < StateAppliedSeq)
		{
			return;
		}
		if (!bOk || !Response.IsValid() || Response->GetResponseCode() != 200)
		{
			HudLine1 = FString::Printf(TEXT("Нет связи с HTML-сервером на ПК %s — проверьте, что на ПК запущены Unreal и BossMode/server.py"), *BossServerBase);
			return;
		}
		TSharedPtr<FJsonObject> Root;
		TSharedRef<TJsonReader<>> Reader = TJsonReaderFactory<>::Create(Response->GetContentAsString());
		if (!FJsonSerializer::Deserialize(Reader, Root) || !Root.IsValid())
		{
			return;
		}
		const TSharedPtr<FJsonObject>* StatePtr = nullptr;
		if (!Root->TryGetObjectField(TEXT("state"), StatePtr) || !StatePtr || !(*StatePtr).IsValid())
		{
			return;
		}
		StateAppliedSeq = Seq;
		const TSharedPtr<FJsonObject>& St = *StatePtr;
		double ArenaMapCX = 16.0, ArenaMapCY = 12.0;

		// Припасы: HTML-сервер сам размещает их на круге; синхронизируем маркеры в Unreal.
		const TSharedPtr<FJsonObject>* MapPtr = nullptr;
		if (St->TryGetObjectField(TEXT("map"), MapPtr) && MapPtr && (*MapPtr).IsValid())
		{
			const TSharedPtr<FJsonObject>& Mp = *MapPtr;
			double MCX = 16.0, MCY = 12.0;
			Mp->TryGetNumberField(TEXT("cx"), MCX);
			Mp->TryGetNumberField(TEXT("cy"), MCY);
			ArenaMapCX = MCX; ArenaMapCY = MCY;
			PendingSupplyAvailable.Reset();
			auto ReadPoints = [this, &Mp, MCX, MCY](const TCHAR* Field, TArray<FVector>& Out, const TCHAR* OnlyType) -> FString
			{
				Out.Reset();
				FString Sig;
				const TArray<TSharedPtr<FJsonValue>>* Arr = nullptr;
				if (Mp->TryGetArrayField(Field, Arr) && Arr)
				{
					for (const TSharedPtr<FJsonValue>& Val : *Arr)
					{
						const TSharedPtr<FJsonObject>* ObjPtr = nullptr;
						if (!Val.IsValid() || !Val->TryGetObject(ObjPtr) || !ObjPtr || !(*ObjPtr).IsValid())
						{
							continue;
						}
						const TSharedPtr<FJsonObject>& O = *ObjPtr;
						if (OnlyType)
						{
							FString Typ;
							O->TryGetStringField(TEXT("type"), Typ);
							if (Typ != OnlyType)
							{
								continue;
							}
						}
						double X = 0.0, Y = 0.0;
						O->TryGetNumberField(TEXT("x"), X);
						O->TryGetNumberField(TEXT("y"), Y);
						const FVector Rel((X - MCX) * 100.0, (Y - MCY) * 100.0, 0.0);
						bool bReady = true;
						O->TryGetBoolField(TEXT("ready"), bReady);
						PendingSupplyAvailable.Add(bReady ? 1 : 0);
						Out.Add(Rel);
						Sig += FString::Printf(TEXT("%.1f,%.1f,%d;"), Rel.X, Rel.Y, bReady ? 1 : 0);
					}
				}
				return Sig;
			};
			const FString SigBoxes = ReadPoints(TEXT("boxes"), PendingSupplyBoxes, nullptr);
			const FString SigSafe = ReadPoints(TEXT("pickups"), PendingSupplySafe, TEXT("safe"));
			const FString SigOpen = ReadPoints(TEXT("pickups"), PendingSupplyOpen, TEXT("open"));
			const FString NewSig = SigBoxes + TEXT("|") + SigSafe + TEXT("|") + SigOpen;
			if (NewSig != SupplySig)
			{
				SupplySig = NewSig;
				bSupplyUpdatePending = true;
			}
		}

		FString Phase = St->GetStringField(TEXT("phase"));
		int32 Round = 0; St->TryGetNumberField(TEXT("round"), Round);
		const FString PrevPhase = LastPhase;
		LastPhase = Phase;
		LastRound = Round;
		if ((Phase != PrevPhase && (Phase == TEXT("lobby") || Phase == TEXT("results")))
			|| (Phase == TEXT("playing") && PrevPhase != TEXT("playing") && PrevPhase != TEXT("paused")))
		{
			// Перед каждым новым раундом (в том числе после завершения мероприятия со сбросом номера)
			// старый VR-игрок вернётся в центр арены. Пауза и продолжение позицию не сбрасывают.
			bNeedPilotReset = true;
		}
		FString PhaseRu = Phase;
		if (Phase == TEXT("lobby")) PhaseRu = TEXT("лобби");
		else if (Phase == TEXT("countdown")) PhaseRu = TEXT("отсчёт");
		else if (Phase == TEXT("playing")) PhaseRu = TEXT("бой");
		else if (Phase == TEXT("paused")) PhaseRu = TEXT("ПАУЗА");
		else if (Phase == TEXT("results")) PhaseRu = TEXT("результаты");
		FString SimSource = TEXT("sim"); St->TryGetStringField(TEXT("sim_source"), SimSource);
		bool bConnected = false; St->TryGetBoolField(TEXT("sim_connected"), bConnected);
		const FString PilotLabel = SimSource == TEXT("unreal") ? TEXT("пилот в шлеме (старый VRPawn, Unreal) — босс ELLIC") : TEXT("ПК-симулятор");
		HudLine2 = FString::Printf(TEXT("Пилот: %s [%s] · раунд %d"), *PilotLabel, bConnected ? TEXT("на связи") : TEXT("нет связи"), Round);

		const TSharedPtr<FJsonObject>* CombatPtr = nullptr;
		if (St->TryGetObjectField(TEXT("combat"), CombatPtr) && CombatPtr && (*CombatPtr).IsValid())
		{
			const TSharedPtr<FJsonObject>& C = *CombatPtr;

			// Охотники (стрелки) из HTML: в Unreal они отображаются нормальными моделями персонажей.
			PendingHunters.Reset();
			const TArray<TSharedPtr<FJsonValue>>* HArr = nullptr;
			if (C->TryGetArrayField(TEXT("hunters"), HArr) && HArr)
			{
				for (const TSharedPtr<FJsonValue>& HV : *HArr)
				{
					const TSharedPtr<FJsonObject>* HObjPtr = nullptr;
					if (!HV.IsValid() || !HV->TryGetObject(HObjPtr) || !HObjPtr || !(*HObjPtr).IsValid())
					{
						continue;
					}
					const TSharedPtr<FJsonObject>& HO = *HObjPtr;
					double HX = ArenaMapCX, HY = ArenaMapCY, HYaw = 0.0;
					HO->TryGetNumberField(TEXT("x"), HX);
					HO->TryGetNumberField(TEXT("y"), HY);
					HO->TryGetNumberField(TEXT("yaw"), HYaw);
					bool bAlive = true, bInactive = false;
					HO->TryGetBoolField(TEXT("alive"), bAlive);
					HO->TryGetBoolField(TEXT("inactive"), bInactive);
					FBossHunterVis Vis;
					Vis.Rel = FVector((HX - ArenaMapCX) * 100.0, (HY - ArenaMapCY) * 100.0, 0.0);
					Vis.Yaw = static_cast<float>(HYaw);
					Vis.bAlive = bAlive && !bInactive;
					double Hp = 0, MaxHp = 0, RespawnIn = 0, ProtectIn = 0;
					HO->TryGetNumberField(TEXT("hp"), Hp);
					HO->TryGetNumberField(TEXT("max_hp"), MaxHp);
					HO->TryGetNumberField(TEXT("respawn_in"), RespawnIn);
					HO->TryGetNumberField(TEXT("protect_in"), ProtectIn);
					HO->TryGetStringField(TEXT("name"), Vis.Name);
					HO->TryGetStringField(TEXT("pid"), Vis.Pid);
					Vis.Hp = FMath::RoundToInt(Hp);
					Vis.MaxHp = FMath::RoundToInt(MaxHp);
					Vis.RespawnIn = static_cast<float>(RespawnIn);
					Vis.ProtectIn = static_cast<float>(ProtectIn);
					PendingHunters.Add(Vis);
				}
				bHuntersUpdatePending = true;
			}

			const TSharedPtr<FJsonObject>* MachinePtr = nullptr;
			double Armor = 0, MaxArmor = 0, Hull = 0, MaxHull = 0, CrewScore = 0, HunterScore = 0, TimeLeft = 0;
			int32 PilotMag = 0, PilotMaxMag = 0;
			bool bMoving = false;
			if (C->TryGetObjectField(TEXT("machine"), MachinePtr) && MachinePtr && (*MachinePtr).IsValid())
			{
				const TSharedPtr<FJsonObject>& M = *MachinePtr;
				M->TryGetNumberField(TEXT("armor"), Armor);
				M->TryGetNumberField(TEXT("max_armor"), MaxArmor);
				M->TryGetNumberField(TEXT("hull"), Hull);
				M->TryGetNumberField(TEXT("max_hull"), MaxHull);
				M->TryGetNumberField(TEXT("pilot_mag"), PilotMag);
				M->TryGetNumberField(TEXT("pilot_max_mag"), PilotMaxMag);
				M->TryGetBoolField(TEXT("moving"), bMoving);
				LastPilotMag = PilotMag;
				bPilotMagKnown = true;
			}
			C->TryGetNumberField(TEXT("crew_score"), CrewScore);
			C->TryGetNumberField(TEXT("hunter_score"), HunterScore);
			C->TryGetNumberField(TEXT("time_left"), TimeLeft);
			double Goal = 0;
			bool bPaused = false;
			C->TryGetNumberField(TEXT("goal"), Goal);
			C->TryGetBoolField(TEXT("paused"), bPaused);
			const FString Mode = C->HasField(TEXT("mode")) ? C->GetStringField(TEXT("mode")) : TEXT("timed");
			const FString TimerStr = Mode == TEXT("timed")
				? FString::Printf(TEXT("%d:%02d"), FMath::FloorToInt(TimeLeft / 60.0f), FMath::FloorToInt(FMath::Fmod(TimeLeft, 60.0f)))
				: TEXT("до победы");
			HudLine1 = FString::Printf(
				TEXT("Фаза: %s · %s · броня %.0f/%.0f · корпус %.0f/%.0f · орудие %d/%d · ELLIC %s · урон ELLIC %.0f : пешие стрелки %.0f"),
				*PhaseRu, *TimerStr, Armor, MaxArmor, Hull, MaxHull, PilotMag, PilotMaxMag,
				bMoving ? TEXT("едет") : TEXT("стоит"), CrewScore, HunterScore);
			if (BossVisuals)
			{
				FBossCabinState CS;
				CS.bActive = true;
				CS.Phase = Phase;
				CS.bMoving = bMoving;
				CS.bPaused = bPaused;
				CS.Round = Round;
				CS.Armor = static_cast<float>(Armor);
				CS.MaxArmor = static_cast<float>(MaxArmor);
				CS.Hull = static_cast<float>(Hull);
				CS.MaxHull = static_cast<float>(MaxHull);
				CS.PilotMag = PilotMag;
				CS.PilotMaxMag = PilotMaxMag;
				CS.CrewScore = static_cast<float>(CrewScore);
				CS.HunterScore = static_cast<float>(HunterScore);
				CS.Goal = static_cast<float>(Goal);
				CS.TimeLeft = static_cast<float>(TimeLeft);
				CS.Mode = Mode;
				BossVisuals->SetCabinState(CS);
				TArray<FBossCabinState> PerPilot;
				PilotMagazines.Reset();
				const TArray<TSharedPtr<FJsonValue>>* Machines = nullptr;
				if (C->TryGetArrayField(TEXT("machines"), Machines) && Machines)
				{
					for (const TSharedPtr<FJsonValue>& V : *Machines)
					{
						const TSharedPtr<FJsonObject> M = V->AsObject();
						if (!M) continue;
						int32 Number = 0;
						M->TryGetNumberField(TEXT("headset_number"), Number);
						if (Number <= 0) continue;
						FBossCabinState Own = CS;
						Own.Slot = Number - 1;
						M->TryGetStringField(TEXT("name"), Own.MachineName);
						M->TryGetNumberField(TEXT("armor"), Own.Armor);
						M->TryGetNumberField(TEXT("max_armor"), Own.MaxArmor);
						M->TryGetNumberField(TEXT("hull"), Own.Hull);
						M->TryGetNumberField(TEXT("max_hull"), Own.MaxHull);
						M->TryGetNumberField(TEXT("pilot_mag"), Own.PilotMag);
						M->TryGetNumberField(TEXT("pilot_max_mag"), Own.PilotMaxMag);
						M->TryGetBoolField(TEXT("moving"), Own.bMoving);
						if (Own.Hull <= 0) Own.PilotMag = 0;
						PilotMagazines.Add(Own.Slot, Own.PilotMag);
						PerPilot.Add(Own);
						if (APawn* Pawn = GetSlotPC(Own.Slot) ? GetSlotPC(Own.Slot)->GetPawn() : nullptr)
						{
							if (FIntProperty* Ammo = FindFProperty<FIntProperty>(Pawn->GetClass(), TEXT("AMMO")))
								Ammo->SetPropertyValue_InContainer(Pawn, Phase == TEXT("playing") ? Own.PilotMag : 0);
						}
					}
				}
				BossVisuals->SetPilotCabinStates(PerPilot);
			}
		}
		else
		{
			HudLine1 = FString::Printf(TEXT("Фаза: %s · раунд %d · бой ещё не начат (запустите раунд на экране зала)"), *PhaseRu, Round);
			if (BossVisuals)
			{
				FBossCabinState Idle;
				Idle.bActive = false;
				Idle.Phase = Phase;
				Idle.Round = Round;
				BossVisuals->SetCabinState(Idle);
				BossVisuals->SetPilotCabinStates({});
				PilotMagazines.Reset();
			}
		}
	});
	Req->ProcessRequest();
}

void AEllicBossGameMode::Tick(float DeltaSeconds)
{
	Super::Tick(DeltaSeconds);

	if (GetNetMode() == NM_Client || !HasAuthority())
	{
		return;
	}

	AEllicArenaGameState* GS = GetArenaGS();
	if (!GS)
	{
		return;
	}

	// Старый GameMode считает таймер матча и может перевести фазу в Waiting/Finished;
	// в Boss-режиме круглая арена всегда в активном состоянии, ждём шлем-клиента с пилотом.
	if (GS->Phase != EEllicArenaPhase::Playing)
	{
		GS->Phase = EEllicArenaPhase::Playing;
	}
	GS->RemainingTime = 99999.0f;
	GS->bBossMode = true;
	GS->bSlot0Connected = GetSlotPC(0) != nullptr;
	GS->bSlot1Connected = GetSlotPC(1) != nullptr;

	Elapsed += DeltaSeconds;

	// Открываем экран зала после короткой паузы, чтобы Python-сервер успел подняться.
	if (!bHallOpened && !bNoBrowser && Elapsed >= 2.0f)
	{
		bHallOpened = true;
#if PLATFORM_WINDOWS
		// Экран зала открывается на ПК вместе с Unreal; сервер и зал — на ПК, не на шлеме.
		FPlatformProcess::LaunchURL(*HallUrl(), nullptr, nullptr);
#else
		UE_LOG(LogTemp, Display, TEXT("EllicBoss: hall is served by the PC host at %s; browser is not opened on this client device"), *HallUrl());
#endif
	}

	// Припасы и модели охотников из /api/sim_state передаём реплицируемому актёру:
	// на ПК он строит их локально, а в шлем-клиент состояния приходят по сети.
	if (BossVisuals)
	{
		if (bSupplyUpdatePending)
		{
			bSupplyUpdatePending = false;
			BossVisuals->SetSupplies(PendingSupplyBoxes, PendingSupplySafe, PendingSupplyOpen, PendingSupplyAvailable);
		}
		if (bHuntersUpdatePending)
		{
			bHuntersUpdatePending = false;
			BossVisuals->SetHunters(PendingHunters);
		}
	}

	// Каждый новый раунд (и после переподключения шлема) старый VRPawn-пилот возвращается в центр арены.
	if (LastPhase == TEXT("playing") && (LastRound != AppliedRound || bNeedPilotReset))
	{
		AppliedRound = LastRound;
		bNeedPilotReset = false;
		TeleportPilotToCenter();
	}

	AEllicArenaPlayerController* PilotPC = Cast<AEllicArenaPlayerController>(GetSlotPC(0));
	if (PilotPC && !bLoggedFirstTick)
	{
		bLoggedFirstTick = true;
		const APawn* PilotPawn = PilotPC->GetPawn();
		UE_LOG(LogTemp, Display, TEXT("EllicBoss: remote headset pilot active, slot 0, old VRPawn=%s, netconn=%s"),
			PilotPawn ? *PilotPawn->GetClass()->GetName() : TEXT("null"),
			PilotPC->GetNetConnection() ? TEXT("yes") : TEXT("no"));
	}
	if (!PilotPC && !bLoggedWaitingForPilot)
	{
		bLoggedWaitingForPilot = true;
		UE_LOG(LogTemp, Display, TEXT("EllicBoss: waiting for headset client (menu -> client) on PC server %s; HTML hall=%s"), *BossServerBase, *HallUrl());
	}

	// Поза и огонь босса приходят из шлема: клиентский AEllicArenaPlayerController шлёт ServerUpdateLeftPose
	// и ServerSetBossFireHeld, сервер сохраняет их в своём контроллере слота 0.
	SendTimer += DeltaSeconds;
	if (SendTimer >= PoseSendInterval)
	{
		SendTimer = 0.0f;
		for (int32 Slot = 0; Slot < Pilots.Num(); ++Slot)
		{
			AEllicArenaPlayerController* Current = Cast<AEllicArenaPlayerController>(GetSlotPC(Slot));
			FVector HeadLoc;
			FRotator HeadRot;
			if (!Current || !Current->bHeadsetReady || !Current->GetServerHeadPose(HeadLoc, HeadRot)) continue;
			// Старая круглая арена: центр = клетка (16,12) HTML-сетки 32x24; 1 м = 100 см.
			// Yaw головы шлема = направление взгляда в мире (0° = +X), совпадает с yaw босса в HTML.
			const FVector Center = GS->ArenaCenter;
			const float GridX = (HeadLoc.X - Center.X) / 100.0f + 16.0f;
			const float GridY = (HeadLoc.Y - Center.Y) / 100.0f + 12.0f;
			// Если VRPawn уже стреляет реальными снарядами-«шариками» (ServerFire), не дублируем огонь
			// hitscan-путём через позу: патрон и попадание засчитывает /api/pilot/shot.
			const float* LastBall = LastPilotBalls.Find(Slot);
			const bool bPoseFire = Current->IsBossFireHeld() && (!LastBall || Elapsed - *LastBall > 1.5f);
			SendPilotPose(Slot, GridX, GridY, HeadRot.Yaw, bPoseFire);
		}
	}

	StateTimer += DeltaSeconds;
	if (StateTimer >= StatePollInterval)
	{
		StateTimer = 0.0f;
		RequestBossState();
	}

	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(0xB0551, 0.3f, FColor::Yellow, TEXT("ELLIC · БОСС ПРОТИВ ЗАЛА — ПК-СЕРВЕР (Unreal) + ПИЛОТ В ШЛЕМЕ (старый VRPawn)"));
		GEngine->AddOnScreenDebugMessage(0xB0552, 0.3f, FColor::Cyan, HudLine1);
		GEngine->AddOnScreenDebugMessage(0xB0553, 0.3f, FColor::White, HudLine2);
		GEngine->AddOnScreenDebugMessage(0xB0554, 0.3f, FColor::Silver,
			FString::Printf(TEXT("Сервер: ПК + Unreal · шлем подключается через меню (client) · зал: %s"), *HallUrl()));
	}
}
