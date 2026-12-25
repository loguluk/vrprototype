#include "EllicBossGameMode.h"

#include "Components/SceneComponent.h"
#include "Dom/JsonObject.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "EllicArenaGameState.h"
#include "EllicArenaPlayerController.h"
#include "EllicArenaTypes.h"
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
	const TCHAR* BossHallUrl = TEXT("http://127.0.0.1:8080/hall");
	const TCHAR* BossPoseUrl = TEXT("http://127.0.0.1:8080/api/pilot/pose");
	const TCHAR* BossStateUrl = TEXT("http://127.0.0.1:8080/api/sim_state");

	constexpr float ArenaRadiusForPilot = 900.0f; // старая круглая арена: радиус 1000 см, игрока держим внутри 900
	constexpr float PilotSpeed = 320.0f;          // см/с = 3.2 м/с, как у ELLIC в HTML-режиме
	constexpr float PilotTurnSpeed = 95.0f;       // град/с при A/D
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

UClass* AEllicBossGameMode::GetDefaultPawnClassForController_Implementation(AController* InController)
{
	// В Boss-режиме локальный игрок на ПК — это старый VR-игрок (VRPawn), он же босс ELLIC.
	return VRPawnClass ? VRPawnClass.Get() : Super::GetDefaultPawnClassForController_Implementation(InController);
}

void AEllicBossGameMode::HandleStartingNewPlayer_Implementation(APlayerController* NewPlayer)
{
	if (!NewPlayer)
	{
		return;
	}
	// В отличие от старой арены, где PC-хост был только наблюдателем, здесь хост получает старого VR-игрока.
	AGameModeBase::HandleStartingNewPlayer_Implementation(NewPlayer);
}

void AEllicBossGameMode::TeleportPilotToCenter()
{
	APawn* Pawn = (Slot0PC ? Slot0PC->GetPawn() : nullptr);
	AEllicArenaGameState* GS = GetArenaGS();
	if (!Pawn)
	{
		return;
	}
	const FVector Center = GS ? GS->ArenaCenter : EllicArenaConst::DefaultCenter();
	PilotYaw = 0.0f;
	Pawn->SetActorLocationAndRotation(FVector(Center.X, Center.Y, Pawn->GetActorLocation().Z), FRotator(0.0f, 0.0f, 0.0f), false, nullptr, ETeleportType::TeleportPhysics);
	bPilotInitialized = true;
}

void AEllicBossGameMode::PostLogin(APlayerController* NewPlayer)
{
	if (!NewPlayer)
	{
		return;
	}
	if (NewPlayer->GetNetConnection() != nullptr)
	{
		// Сетевой шлем (если подключён) обрабатывается старым кодом арены как обычно.
		AEllicArenaGameMode::PostLogin(NewPlayer);
		return;
	}

	// Локальный игрок на копии карты: старый VR-игрок = босс ELLIC.
	AGameModeBase::PostLogin(NewPlayer);
	Slot0PC = NewPlayer;
	HostPC = nullptr;
	if (AEllicArenaPlayerController* APC = Cast<AEllicArenaPlayerController>(NewPlayer))
	{
		APC->SetArenaSlot(0);
		APC->SetBossPilotLocal(true);
	}
	if (AEllicArenaGameState* GS = GetArenaGS())
	{
		GS->ArenaCenter = EllicArenaConst::DefaultCenter();
		GS->Phase = EEllicArenaPhase::Playing;
		GS->RemainingTime = 99999.0f;
		GS->bSlot0Connected = true;
		GS->bSlot1Connected = false;
		GS->Side0 = EEllicSide::Sharks;
		GS->Side1 = EEllicSide::Robots;
		GS->ForceNetUpdate();
	}
	TeleportPilotToCenter();
	if (APawn* P = NewPlayer->GetPawn())
	{
		NewPlayer->SetViewTargetWithBlend(P, 0.0f);
		NewPlayer->SetControlRotation(FRotator::ZeroRotator);
	}
	UE_LOG(LogTemp, Display, TEXT("EllicBoss: local host is the old VR player (boss ELLIC), pawn=%s"),
		NewPlayer->GetPawn() ? *NewPlayer->GetPawn()->GetClass()->GetName() : TEXT("null"));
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
		GS->ArenaCenter = EllicArenaConst::DefaultCenter();
		GS->Phase = EEllicArenaPhase::Playing;
		GS->RemainingTime = 99999.0f;
		GS->bSlot0Connected = (Slot0PC != nullptr);
		GS->ForceNetUpdate();
	}

	bNoBrowser = FParse::Param(FCommandLine::Get(), TEXT("BossNoBrowser"));
	StartBossWebServer();
	UE_LOG(LogTemp, Display, TEXT("EllicBoss: Unreal Boss bridge started on copy of old round VR map; hall=%s, noBrowser=%d"), BossHallUrl, bNoBrowser ? 1 : 0);
}

void AEllicBossGameMode::StartBossWebServer()
{
	if (GetNetMode() == NM_Client)
	{
		return;
	}

	// Если локальный HTML-сервер уже запущен (например, вручную), второй процесс не нужен.
	{
		TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Check = FHttpModule::Get().CreateRequest();
		Check->SetURL(TEXT("http://127.0.0.1:8080/api/hall"));
		Check->SetVerb(TEXT("GET"));
		Check->SetTimeout(0.7f);
		if (Check->ProcessRequest() && Check->GetResponse().IsValid() && Check->GetResponse()->GetResponseCode() == 200)
		{
			UE_LOG(LogTemp, Display, TEXT("EllicBoss: BossMode web server already running on port 8080"));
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
		UE_LOG(LogTemp, Warning, TEXT("EllicBoss: BossMode/server.py not found near project/exe; HTML part not started. Start it manually: python BossMode/server.py --port 8080"));
		return;
	}

	const FString ScriptDir = FPaths::GetPath(ScriptPath);
	FString CmdExe = FPlatformMisc::GetEnvironmentVariable(TEXT("ComSpec"));
	if (CmdExe.IsEmpty())
	{
		CmdExe = TEXT("C:\\Windows\\System32\\cmd.exe");
	}
	// pythonw без консольного окна (не мешает окну пилота и не создаёт лишний терминал)
	const FString Args = FString::Printf(TEXT("/c pythonw \"%s\" --port 8080"), *ScriptPath);
	uint32 ProcessId = 0;
	FProcHandle Proc = FPlatformProcess::CreateProc(*CmdExe, *Args, true, true, true, &ProcessId, 0, *ScriptDir, nullptr, nullptr);
	if (Proc.IsValid())
	{
		FPlatformProcess::CloseProc(Proc);
		UE_LOG(LogTemp, Display, TEXT("EllicBoss: spawned BossMode web server (pid=%u, script=%s)"), ProcessId, *ScriptPath);
	}
	else
	{
		UE_LOG(LogTemp, Warning, TEXT("EllicBoss: failed to spawn BossMode server. Start manually: python \"%s\" --port 8080"), *ScriptPath);
	}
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
		UE_LOG(LogTemp, Display, TEXT("EllicBoss: sending first pose of old VR player %s"), *Payload);
	}

	TSharedRef<IHttpRequest, ESPMode::ThreadSafe> Req = FHttpModule::Get().CreateRequest();
	Req->SetURL(BossPoseUrl);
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
			UE_LOG(LogTemp, Warning, TEXT("EllicBoss: POST /api/pilot/pose failed (code=%d). HTML-сервер на 8080 ещё не готов или недоступен."),
				Response.IsValid() ? Response->GetResponseCode() : 0);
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
	Req->SetURL(BossStateUrl);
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
			HudLine1 = TEXT("Нет связи с HTML-сервером 127.0.0.1:8080 — проверьте, что запущен BossMode/server.py");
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
		const FString PilotLabel = SimSource == TEXT("unreal") ? TEXT("старый VR-игрок (Unreal) — босс ELLIC") : TEXT("ПК-симулятор");
		HudLine2 = FString::Printf(TEXT("Пилот: %s [%s] · раунд %d"), *PilotLabel, bConnected ? TEXT("на связи") : TEXT("нет связи"), Round);

		const TSharedPtr<FJsonObject>* CombatPtr = nullptr;
		if (St->TryGetObjectField(TEXT("combat"), CombatPtr) && CombatPtr && (*CombatPtr).IsValid())
		{
			const TSharedPtr<FJsonObject>& C = *CombatPtr;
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
			const FString Mode = C->HasField(TEXT("mode")) ? C->GetStringField(TEXT("mode")) : TEXT("timed");
			const FString TimerStr = Mode == TEXT("timed")
				? FString::Printf(TEXT("%d:%02d"), FMath::FloorToInt(TimeLeft / 60.0f), FMath::FloorToInt(FMath::Fmod(TimeLeft, 60.0f)))
				: TEXT("до победы");
			HudLine1 = FString::Printf(
				TEXT("Фаза: %s · %s · броня %.0f/%.0f · корпус %.0f/%.0f · орудие %d/%d · ELLIC %s · урон экипаж %.0f : охотники %.0f"),
				*PhaseRu, *TimerStr, Armor, MaxArmor, Hull, MaxHull, PilotMag, PilotMaxMag,
				bMoving ? TEXT("едет") : TEXT("стоит"), CrewScore, HunterScore);
		}
		else
		{
			HudLine1 = FString::Printf(TEXT("Фаза: %s · раунд %d · бой ещё не начат (запустите раунд на экране зала)"), *PhaseRu, Round);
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

	// Старый GameMode считает таймер матча и может перевести фазу в Finished; в Boss-режиме
	// старая круглая арена и старый VR-игрок всегда остаются в активном состоянии.
	if (AEllicArenaGameState* GS = GetArenaGS())
	{
		if (GS->Phase != EEllicArenaPhase::Playing)
		{
			GS->Phase = EEllicArenaPhase::Playing;
		}
		GS->RemainingTime = 99999.0f;
	}

	Elapsed += DeltaSeconds;

	// Открываем экран зала после короткой паузы, чтобы Python-сервер успел подняться.
	if (!bHallOpened && !bNoBrowser && Elapsed >= 2.0f)
	{
		bHallOpened = true;
		FPlatformProcess::LaunchURL(BossHallUrl, nullptr, nullptr);
	}

	APlayerController* PC = Slot0PC.Get();
	if (!PC)
	{
		return;
	}
	APawn* Pawn = PC->GetPawn();
	if (!Pawn)
	{
		return;
	}

	if (!bInputConfigured)
	{
		PC->SetInputMode(FInputModeGameOnly());
		PC->bShowMouseCursor = false;
		PC->SetViewTargetWithBlend(Pawn, 0.0f);
		bInputConfigured = true;
	}
	if (!bLoggedFirstTick)
	{
		bLoggedFirstTick = true;
		UE_LOG(LogTemp, Display, TEXT("EllicBoss: pilot tick active, old VR player pawn=%s at (%.0f,%.0f,%.0f)"),
			*Pawn->GetClass()->GetName(), Pawn->GetActorLocation().X, Pawn->GetActorLocation().Y, Pawn->GetActorLocation().Z);
	}

	AEllicArenaGameState* GS = GetArenaGS();
	const FVector Center = GS ? GS->ArenaCenter : EllicArenaConst::DefaultCenter();
	if (CachedPawn != Pawn)
	{
		CachedPawn = Pawn;
		bPilotInitialized = false;
	}
	if (!bPilotInitialized)
	{
		PilotYaw = Pawn->GetActorRotation().Yaw;
		bPilotInitialized = true;
	}

	// Каждый новый раунд старый VR-игрок (босс ELLIC) начинает из центра круглой арены.
	if (LastPhase == TEXT("playing") && (LastRound != AppliedRound || bNeedPilotReset))
	{
		AppliedRound = LastRound;
		bNeedPilotReset = false;
		TeleportPilotToCenter();
	}

	// ПК-управление старым VR-игроком (работает и без шлема): W/S — ход, A/D — поворот.
	const float ForwardInput = ((PC->IsInputKeyDown(EKeys::W) || PC->IsInputKeyDown(EKeys::Up)) ? 1.0f : 0.0f)
		- ((PC->IsInputKeyDown(EKeys::S) || PC->IsInputKeyDown(EKeys::Down)) ? 1.0f : 0.0f);
	const float TurnInput = ((PC->IsInputKeyDown(EKeys::D) || PC->IsInputKeyDown(EKeys::Right)) ? 1.0f : 0.0f)
		- ((PC->IsInputKeyDown(EKeys::A) || PC->IsInputKeyDown(EKeys::Left)) ? 1.0f : 0.0f);
	PilotYaw = FRotator::NormalizeAxis(PilotYaw + TurnInput * PilotTurnSpeed * DeltaSeconds);
	const FVector Forward = FRotator(0.0f, PilotYaw, 0.0f).Vector();

	FVector Loc = Pawn->GetActorLocation();
	FVector Target = Loc + Forward * ForwardInput * PilotSpeed * DeltaSeconds;
	// Держим пилота внутри круглой арены (радиус 1000 см, запас 100 см).
	FVector2D Offset(Target.X - Center.X, Target.Y - Center.Y);
	if (Offset.Size() > ArenaRadiusForPilot)
	{
		Offset = Offset.GetSafeNormal() * ArenaRadiusForPilot;
		Target.X = Center.X + Offset.X;
		Target.Y = Center.Y + Offset.Y;
	}
	Pawn->SetActorLocationAndRotation(Target, FRotator(0.0f, PilotYaw, 0.0f), false, nullptr, ETeleportType::TeleportPhysics);

	const FVector After = Pawn->GetActorLocation();
	// Огонь основного орудия: ЛКМ/Пробел на ПК или левый триггер VR-контроллера (как в старой арене).
	auto IsTriggerHeld = [PC](const TCHAR* ClickName, const TCHAR* AxisName) -> bool
	{
		const FKey ClickKey = FKey(FName(ClickName));
		const FKey AxisKey = FKey(FName(AxisName));
		return PC->IsInputKeyDown(ClickKey) || PC->GetInputAnalogKeyState(AxisKey) > 0.35f;
	};
	const bool bFire = PC->IsInputKeyDown(EKeys::LeftMouseButton) || PC->IsInputKeyDown(EKeys::SpaceBar)
		|| IsTriggerHeld(TEXT("PICOTouch_Left_Trigger_Click"), TEXT("PICOTouch_Left_Trigger_Axis"))
		|| IsTriggerHeld(TEXT("PICOTouch_Left_Grip_Click"), TEXT("PICOTouch_Left_Grip_Axis"))
		|| IsTriggerHeld(TEXT("OculusTouch_Left_Trigger_Click"), TEXT("OculusTouch_Left_Trigger_Axis"))
		|| IsTriggerHeld(TEXT("Vive_Left_Trigger_Click"), TEXT("Vive_Left_Trigger_Axis"))
		|| IsTriggerHeld(TEXT("ValveIndex_Left_Trigger_Click"), TEXT("ValveIndex_Left_Trigger_Axis"));

	SendTimer += DeltaSeconds;
	if (SendTimer >= PoseSendInterval)
	{
		SendTimer = 0.0f;
		// Старая круглая арена: центр (0,0) = клетка (16,12) HTML-сетки 32x24; 1 м = 100 см.
		const float GridX = (After.X - Center.X) / 100.0f + 16.0f;
		const float GridY = (After.Y - Center.Y) / 100.0f + 12.0f;
		SendPilotPose(GridX, GridY, PilotYaw, bFire);
	}

	StateTimer += DeltaSeconds;
	if (StateTimer >= StatePollInterval)
	{
		StateTimer = 0.0f;
		RequestBossState();
	}

	if (GEngine)
	{
		GEngine->AddOnScreenDebugMessage(0xB0551, 0.3f, FColor::Yellow, TEXT("ELLIC · БОСС ПРОТИВ ЗАЛА — СТАРЫЙ VR-ИГРОК (Unreal) = БОСС ELLIC"));
		GEngine->AddOnScreenDebugMessage(0xB0552, 0.3f, FColor::Cyan, HudLine1);
		GEngine->AddOnScreenDebugMessage(0xB0553, 0.3f, FColor::White, HudLine2);
		GEngine->AddOnScreenDebugMessage(0xB0554, 0.3f, FColor::Silver,
			TEXT("W/S — вперёд/назад · A/D — поворот · ЛКМ/Пробел — огонь · экран зала: http://127.0.0.1:8080/hall"));
	}
}
