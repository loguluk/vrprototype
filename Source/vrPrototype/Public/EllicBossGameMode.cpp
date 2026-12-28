#include "EllicBossGameMode.h"

#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EllicArenaGameState.h"
#include "EllicArenaPlayerController.h"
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
	AEllicArenaGameState* GS = GetArenaGS();
	const FVector Center = GS ? GS->ArenaCenter : EllicArenaConst::DefaultCenter();
	const FVector CenterLoc(Center.X, Center.Y, GS ? GS->GetSpawnLocation(0).Z : 0.0f);
	if (Slot0PC)
	{
		if (Slot0PC->GetNetConnection() != nullptr)
		{
			// Шлем-клиент: переводим его старый VRPawn в центр арены (серверный RPC).
			if (AEllicArenaPlayerController* APC = Cast<AEllicArenaPlayerController>(Slot0PC))
			{
				APC->ClientTeleportPawn(FVector(Center.X, Center.Y, 0.0f), FRotator::ZeroRotator);
			}
		}
		else if (APawn* Pawn = Slot0PC->GetPawn())
		{
			Pawn->SetActorLocationAndRotation(FVector(Center.X, Center.Y, Pawn->GetActorLocation().Z), FRotator(0.0f, 0.0f, 0.0f), false, nullptr, ETeleportType::TeleportPhysics);
		}
	}
}

void AEllicBossGameMode::PostLogin(APlayerController* NewPlayer)
{
	if (!NewPlayer)
	{
		return;
	}
	if (NewPlayer->GetNetConnection() == nullptr)
	{
		// ПК-хост — неподвижный сервер-наблюдатель, как в старой арене. Он не играет и не получает VR-игрока.
		AEllicArenaGameMode::PostLogin(NewPlayer);
		if (AEllicArenaGameState* GS = GetArenaGS())
		{
			GS->bBossMode = true;
			GS->ArenaCenter = EllicArenaConst::DefaultCenter();
			GS->Phase = EEllicArenaPhase::Playing;
			GS->RemainingTime = 99999.0f;
			GS->bSlot0Connected = (Slot0PC != nullptr);
			GS->bSlot1Connected = false;
			GS->ForceNetUpdate();
		}
		UE_LOG(LogTemp, Display, TEXT("EllicBoss: PC host is non-playing server (old flow, spectator), waiting for headset client to join as boss ELLIC"));
		return;
	}

	// В режиме «Босс против зала» один пилот в шлеме — слот 0. Второй шлем не нужен.
	if (Slot0PC != nullptr && Slot0PC != NewPlayer)
	{
		UE_LOG(LogTemp, Warning, TEXT("EllicBoss: rejecting extra remote client - boss pilot (slot 0) is already occupied"));
		if (GameSession)
		{
			GameSession->KickPlayer(NewPlayer, FText::FromString(TEXT("В режиме «Босс против зала» уже подключён пилот.")));
		}
		return;
	}

	// Старый код арены: выдаёт VRPawn (PawnClass), назначает слот 0, сажает в центр арены и шлёт ClientTeleportPawn.
	AEllicArenaGameMode::PostLogin(NewPlayer);
	if (AEllicArenaGameState* GS = GetArenaGS())
	{
		GS->bBossMode = true;
		GS->ArenaCenter = EllicArenaConst::DefaultCenter();
		GS->Phase = EEllicArenaPhase::Playing;
		GS->RemainingTime = 99999.0f;
		GS->bSlot0Connected = (Slot0PC != nullptr);
		GS->bSlot1Connected = false;
		GS->ForceNetUpdate();
	}
	bNeedPilotReset = true;
	TeleportPilotToCenter();
	UE_LOG(LogTemp, Display, TEXT("EllicBoss: remote headset pilot joined slot 0 (boss ELLIC), pawn=%s"),
		NewPlayer->GetPawn() ? *NewPlayer->GetPawn()->GetClass()->GetName() : TEXT("null"));
}

void AEllicBossGameMode::Logout(AController* Exiting)
{
	AEllicArenaGameMode::Logout(Exiting);
	bNeedPilotReset = true;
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
		GS->bSlot0Connected = (Slot0PC != nullptr);
		GS->bSlot1Connected = false;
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
	// Если локальный HTML-сервер уже запущен (например, вручную), второй процесс не нужен.
	{
		TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Check = FHttpModule::Get().CreateRequest();
		Check->SetURL(HallCheckUrl());
		Check->SetVerb(TEXT("GET"));
		Check->SetTimeout(0.7f);
		if (Check->ProcessRequest() && Check->GetResponse().IsValid() && Check->GetResponse()->GetResponseCode() == 200)
		{
			UE_LOG(LogTemp, Display, TEXT("EllicBoss: BossMode web server already running on PC at %s"), *BossServerBase);
			return;
		}
	}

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

void AEllicBossGameMode::SendPilotPose(float GridX, float GridY, float Yaw, bool bFire)
{
	if (PoseInFlight >= 3)
	{
		return;
	}
	const FString Payload = FString::Printf(
		TEXT("{\"x\":%.3f,\"y\":%.3f,\"yaw\":%.2f,\"fire\":%s,\"source\":\"unreal\"}"),
		GridX, GridY, Yaw, bFire ? TEXT("true") : TEXT("false"));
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
	++PoseInFlight;
	Req->OnProcessRequestComplete().BindLambda([this](FHttpRequestPtr, FHttpResponsePtr Response, bool bOk)
	{
		PoseInFlight = FMath::Max(0, PoseInFlight - 1);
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
	Req->ProcessRequest();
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
	Req->OnProcessRequestComplete().BindLambda([this, Seq](FHttpRequestPtr, FHttpResponsePtr Response, bool bOk)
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
			auto ReadPoints = [&Mp, MCX, MCY](const TCHAR* Field, TArray<FVector>& Out, const TCHAR* OnlyType) -> FString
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
						Out.Add(Rel);
						Sig += FString::Printf(TEXT("%.1f,%.1f;"), Rel.X, Rel.Y);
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
		if (Phase == TEXT("lobby") || Phase == TEXT("results") || (Phase == TEXT("playing") && PrevPhase != TEXT("playing") && PrevPhase != TEXT("paused")))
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
				TEXT("Фаза: %s · %s · броня %.0f/%.0f · корпус %.0f/%.0f · орудие %d/%d · ELLIC %s · урон экипаж %.0f : охотники %.0f"),
				*PhaseRu, *TimerStr, Armor, MaxArmor, Hull, MaxHull, PilotMag, PilotMaxMag,
				bMoving ? TEXT("едет") : TEXT("стоит"), CrewScore, HunterScore);
			if (BossVisuals)
			{
				FBossCabinState CS;
				CS.bActive = true;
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
			}
		}
		else
		{
			HudLine1 = FString::Printf(TEXT("Фаза: %s · раунд %d · бой ещё не начат (запустите раунд на экране зала)"), *PhaseRu, Round);
			if (BossVisuals)
			{
				FBossCabinState Idle;
				Idle.bActive = false;
				Idle.Round = Round;
				BossVisuals->SetCabinState(Idle);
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
	GS->bSlot0Connected = (Slot0PC != nullptr);
	GS->bSlot1Connected = false;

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
			BossVisuals->SetSupplies(PendingSupplyBoxes, PendingSupplySafe, PendingSupplyOpen);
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

	AEllicArenaPlayerController* PilotPC = Cast<AEllicArenaPlayerController>(Slot0PC);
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
		FVector HeadLoc = FVector::ZeroVector;
		FRotator HeadRot = FRotator::ZeroRotator;
		if (PilotPC && PilotPC->GetServerHeadPose(HeadLoc, HeadRot))
		{
			// Старая круглая арена: центр = клетка (16,12) HTML-сетки 32x24; 1 м = 100 см.
			// Yaw головы шлема = направление взгляда в мире (0° = +X), совпадает с yaw босса в HTML.
			const FVector Center = GS->ArenaCenter;
			const float GridX = (HeadLoc.X - Center.X) / 100.0f + 16.0f;
			const float GridY = (HeadLoc.Y - Center.Y) / 100.0f + 12.0f;
			SendPilotPose(GridX, GridY, HeadRot.Yaw, PilotPC->IsBossFireHeld());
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
