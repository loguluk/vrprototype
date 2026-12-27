#include "EllicBossGameMode.h"

#include "Components/SceneComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Dom/JsonObject.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/Engine.h"
#include "Engine/SkeletalMesh.h"
#include "Engine/Texture2D.h"
#include "Animation/SkeletalMeshActor.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "EllicArenaGameState.h"
#include "EllicArenaPlayerController.h"
#include "EllicArenaStyle.h"
#include "EllicArenaTypes.h"
#include "Materials/MaterialInterface.h"
#include "Materials/MaterialInstanceDynamic.h"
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

	// В Boss-режиме старый робот-аватар ELLIC меньше: 1.4 м * 0.72 ≈ 1.0 м.
	AEllicArenaPlayerController::SetBossRobotScale(0.72f);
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
	UE_LOG(LogTemp, Display, TEXT("EllicBoss: Unreal Boss bridge started on copy of old round VR map; server=%s (PC+Unreal host, headset/phones are clients), hall=%s, noBrowser=%d"), *BossServerBase, *HallUrl(), bNoBrowser ? 1 : 0);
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

void AEllicBossGameMode::ApplySupplyVisuals()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	for (AActor* A : SupplyActors)
	{
		if (IsValid(A))
		{
			A->Destroy();
		}
	}
	SupplyActors.Reset();
	if (!SupplyMatBox) { SupplyMatBox = EllicArenaStyle::MakeColorMID(this, FLinearColor(1.0f, 0.80f, 0.08f, 1.0f)); }
	if (!SupplyMatSafe) { SupplyMatSafe = EllicArenaStyle::MakeColorMID(this, FLinearColor(0.13f, 0.80f, 0.38f, 1.0f)); }
	if (!SupplyMatOpen) { SupplyMatOpen = EllicArenaStyle::MakeColorMID(this, FLinearColor(0.13f, 0.83f, 0.93f, 1.0f)); }
	const FVector Center = (GetArenaGS() ? GetArenaGS()->ArenaCenter : EllicArenaConst::DefaultCenter());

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
	for (int32 i = 0; i < PendingSupplyBoxes.Num(); ++i)
	{
		// Жёлтая коробка экипажа: куб 45 см на полу.
		SpawnMarker(Cube, PendingSupplyBoxes[i], 22.5f, FVector(0.45f, 0.45f, 0.45f), SupplyMatBox);
	}
	for (int32 i = 0; i < PendingSupplySafe.Num(); ++i)
	{
		// Зелёная точка +1: плоский цилиндр + светящаяся сфера.
		SpawnMarker(Cylinder, PendingSupplySafe[i], 3.0f, FVector(0.55f, 0.55f, 0.06f), SupplyMatSafe);
		SpawnMarker(Sphere, PendingSupplySafe[i], 38.0f, FVector(0.16f), SupplyMatSafe);
	}
	for (int32 i = 0; i < PendingSupplyOpen.Num(); ++i)
	{
		// Голубая точка +3: плоский цилиндр + светящаяся сфера.
		SpawnMarker(Cylinder, PendingSupplyOpen[i], 3.0f, FVector(0.55f, 0.55f, 0.06f), SupplyMatOpen);
		SpawnMarker(Sphere, PendingSupplyOpen[i], 38.0f, FVector(0.16f), SupplyMatOpen);
	}
	UE_LOG(LogTemp, Display, TEXT("EllicBoss: auto supplies spawned in Unreal: boxes=%d safe=%d open=%d"),
		PendingSupplyBoxes.Num(), PendingSupplySafe.Num(), PendingSupplyOpen.Num());
}

void AEllicBossGameMode::SyncHunterVisuals()
{
	UWorld* World = GetWorld();
	if (!World)
	{
		return;
	}
	if (!HunterMesh)
	{
		// Нормальная 3D-модель врага (не куб и не блочный персонаж): скелетный меш мех-стрелка SK_ISO_Mech.
		// Запасной вариант — скелетный меш Player, если модельный ассет почему-то недоступен.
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
	const int32 Want = PendingHunters.Num();
	while (HunterActors.Num() < Want)
	{
		FActorSpawnParameters Params;
		Params.SpawnCollisionHandlingOverride = ESpawnActorCollisionHandlingMethod::AlwaysSpawn;
		ASkeletalMeshActor* A = World->SpawnActor<ASkeletalMeshActor>(ASkeletalMeshActor::StaticClass(), FVector::ZeroVector, FRotator::ZeroRotator, Params);
		if (!A)
		{
			break;
		}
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
	const FVector Center = GetArenaGS() ? GetArenaGS()->ArenaCenter : EllicArenaConst::DefaultCenter();
	for (int32 i = 0; i < Want && i < HunterActors.Num(); ++i)
	{
		ASkeletalMeshActor* A = HunterActors[i];
		if (!IsValid(A))
		{
			continue;
		}
		const FBossHunterVis& H = PendingHunters[i];
		A->SetActorHiddenInGame(!H.bAlive);
		if (H.bAlive)
		{
			const FVector Loc(Center.X + H.Rel.X, Center.Y + H.Rel.Y, Center.Z + HunterFloorZ);
			A->SetActorLocationAndRotation(Loc, FRotator(0.0f, H.Yaw, 0.0f), false, nullptr, ETeleportType::TeleportPhysics);
		}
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
		const FString PilotLabel = SimSource == TEXT("unreal") ? TEXT("старый VR-игрок (Unreal) — босс ELLIC") : TEXT("ПК-симулятор");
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
					HO->TryGetStringField(TEXT("hero"), Vis.Hero);
					PendingHunters.Add(Vis);
				}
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
#if PLATFORM_WINDOWS
		// Экран зала открывается на ПК вместе с Unreal; сервер и зал — на ПК, не на шлеме.
		FPlatformProcess::LaunchURL(*HallUrl(), nullptr, nullptr);
#else
		UE_LOG(LogTemp, Display, TEXT("EllicBoss: hall is served by the PC host at %s; browser is not opened on this client device"), *HallUrl());
#endif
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
	if (bSupplyUpdatePending)
	{
		bSupplyUpdatePending = false;
		ApplySupplyVisuals();
	}
	SyncHunterVisuals();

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
			FString::Printf(TEXT("W/S — ход · A/D — поворот · ЛКМ/Пробел — огонь · зал: %s · F7 — старая арена / F8 — Босс"), *HallUrl()));
	}
}
