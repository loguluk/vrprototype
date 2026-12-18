#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "EllicTelemetryStore.h"
#include "EllicTelemetryTypes.h"
#include "EllicTelemetryActor.generated.h"

USTRUCT(BlueprintType)
struct FEllicMotionData
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 Timestamp = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	float RawAngle = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	float ContAngle = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	float Speed = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int32 Mode = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	bool bBrakeLeft = false;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	bool bBrakeRight = false;
};

/** Структура данных телеметрии для HUD пилота (совместимость со старыми блюпринтами). */
USTRUCT(BlueprintType)
struct FEllicPilotHudData
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|HUD")
	float RawAngle = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|HUD")
	float ContAngle = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|HUD")
	int32 Mode = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|HUD")
	int32 Flags = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|HUD")
	bool bInTurnZone = false;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|HUD")
	int32 FireCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|HUD")
	bool bIsFiring = false;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|HUD")
	float LeftVbus = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|HUD")
	float RightVbus = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|HUD")
	float BatteryVoltage = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|HUD")
	float TotalPowerWatts = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|HUD")
	bool bSystemReady = false;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|HUD")
	bool bHasError = false;
};

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnMotionDataReceived, const FEllicMotionData&, MotionData);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnTelemetryRawReceived, FString, RawString);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnPilotHudDataReceived, const FEllicPilotHudData&, HudData);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnTelemetryPacketReceived, const FEllicTelemetryPacket&, Packet);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnTelemetryStateReceived, const FEllicTelemetryState&, State);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnEllicFireEvent, const FEllicMotionRecord&, Motion);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnEllicCleanTelemetry, const FEllicCleanTelemetry&, Telemetry);
DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FOnEllicCleanTelemetryString, FString, Text);

/**
 * Принимает BLE-чанки от AEllicBluetoothManager, собирает строки протокола v3.3
 * (M/L/R/E/D/C) и выдаёт:
 *  - OnTelemetryPacketReceived - один пакет (все записи с одинаковым ts);
 *  - OnTelemetryStateReceived  - склеенное последнее состояние всех каналов;
 *  - OnPilotHudDataReceived    - старый HUD для совместимости.
 */
UCLASS()
class VRPROTOTYPE_API AEllicTelemetryActor : public AActor
{
	GENERATED_BODY()

public:
	AEllicTelemetryActor();

	UPROPERTY(BlueprintAssignable, Category = "ELLIC|Events")
	FOnMotionDataReceived OnMotionDataReceived;

	UPROPERTY(BlueprintAssignable, Category = "ELLIC|Events")
	FOnTelemetryRawReceived OnTelemetryRawReceived;

	UPROPERTY(BlueprintAssignable, Category = "ELLIC|Events")
	FOnPilotHudDataReceived OnPilotHudDataReceived;

	/** Полный пакет v3.3. bComplete = пришли все шесть записей. */
	UPROPERTY(BlueprintAssignable, Category = "ELLIC|Events")
	FOnTelemetryPacketReceived OnTelemetryPacketReceived;

	/** Последнее склеенное состояние (обновляется на каждом пакете). */
	UPROPERTY(BlueprintAssignable, Category = "ELLIC|Events")
	FOnTelemetryStateReceived OnTelemetryStateReceived;

	/** Немедленное событие изменения кнопки стрельбы (не ждёт полного пакета). */
	UPROPERTY(BlueprintAssignable, Category = "ELLIC|Events")
	FOnEllicFireEvent OnFireEvent;

	/** Чистый снимок M/L/R — приходит на каждом пакете, без сырых чанков. */
	UPROPERTY(BlueprintAssignable, Category = "ELLIC|Events")
	FOnEllicCleanTelemetry OnCleanTelemetryReceived;

	/** Готовая строка для TextBlock — приходит на каждом пакете. */
	UPROPERTY(BlueprintAssignable, Category = "ELLIC|Events")
	FOnEllicCleanTelemetryString OnCleanTelemetryStringReceived;

	/** Через сколько секунд без пакетов данные считаются устаревшими. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "ELLIC|Telemetry")
	float StaleTimeoutSeconds = 1.0f;

	UFUNCTION(BlueprintCallable, Category = "ELLIC|Telemetry")
	void FeedBleBytes(const TArray<uint8>& RawBytes);

	UFUNCTION(BlueprintCallable, Category = "ELLIC|Telemetry")
	void FeedBleString(const FString& RawString);

	/** Разобрать текст с строками протокола (для replay без железа). */
	UFUNCTION(BlueprintCallable, Category = "ELLIC|Telemetry")
	void FeedTelemetryText(const FString& Text);

	/** Загрузить и разобрать .txt с сырыми строками протокола. */
	UFUNCTION(BlueprintCallable, Category = "ELLIC|Telemetry")
	bool FeedTelemetryFile(const FString& FilePath);

	/** Полный сброс: буфер, пакет, состояние, история графиков. */
	UFUNCTION(BlueprintCallable, Category = "ELLIC|Telemetry")
	void ResetTelemetry();

	/** Вызывать при потере BLE-соединения: сбрасывает недособранный пакет и помечает данные stale. */
	UFUNCTION(BlueprintCallable, Category = "ELLIC|Telemetry")
	void NotifyConnectionLost();

	/** Последнее состояние с актуальным возрастом данных. */
	UFUNCTION(BlueprintPure, Category = "ELLIC|Telemetry")
	FEllicTelemetryState GetTelemetryState() const;

	/** Только нужные значения M/L/R для датчиков, без сырых чанков. */
	UFUNCTION(BlueprintPure, Category = "ELLIC|Telemetry")
	FEllicCleanTelemetry GetCleanTelemetry() const;

	/** Готовая строка для TextBlock: raw, cont, mode, скорость, батарея, мощность. */
	UFUNCTION(BlueprintPure, Category = "ELLIC|Telemetry")
	FString GetCleanTelemetryString() const;

	/** То же, но сразу FText — удобно для биндинга TextBlock.Text. */
	UFUNCTION(BlueprintPure, Category = "ELLIC|Telemetry")
	FText GetCleanText() const;

	/** Последний собранный пакет (может быть неполным). */
	UFUNCTION(BlueprintPure, Category = "ELLIC|Telemetry")
	FEllicTelemetryPacket GetLastPacket() const { return CurrentPacket; }

	UFUNCTION(BlueprintPure, Category = "ELLIC|Telemetry")
	bool IsTelemetryStale() const;

	UFUNCTION(BlueprintPure, Category = "ELLIC|Telemetry")
	float GetTelemetryAgeSeconds() const;

	/** Число полных пакетов. */
	UFUNCTION(BlueprintPure, Category = "ELLIC|Telemetry")
	int32 GetPacketCount() const { return CompletePackets; }

	UFUNCTION(BlueprintPure, Category = "ELLIC|Telemetry")
	int32 GetPartialPacketCount() const { return PartialPackets; }

	/** Число отброшенных/битых строк. */
	UFUNCTION(BlueprintPure, Category = "ELLIC|Telemetry")
	int32 GetBadLineCount() const { return BadLines; }

	/** Диагностика: сколько чанков/строк пришло и что было в последней строке. */
	UFUNCTION(BlueprintPure, Category = "ELLIC|Telemetry")
	FString GetTelemetryDebugString() const;

	UFUNCTION(BlueprintPure, Category = "ELLIC|Telemetry")
	int32 GetRawChunkCount() const { return RawChunkCount; }

	UFUNCTION(BlueprintPure, Category = "ELLIC|Telemetry")
	int32 GetLineCount() const { return LineCount; }

	UFUNCTION(BlueprintPure, Category = "ELLIC|Telemetry")
	FString GetLastLine() const { return LastLine; }

	const FEllicTelemetryStore& GetStore() const { return Store; }

private:
	void ProcessLine(const FString& Line);

	void ApplyMotion(const FEllicMotionRecord& Record);
	void ApplyWheel(bool bLeft, const FEllicWheelRecord& Record);
	void ApplyErrors(const FEllicErrorRecord& Record);
	void ApplyDiag(const FEllicDiagRecord& Record);
	void ApplyFrames(const FEllicFrameCounts& Record);

	/** Начинает новый пакет, если пришёл другой timestamp. */
	void EnsurePacketFor(int64 RawTimestamp);

	/** Завершает текущий пакет, обновляет состояние и рассылает события. */
	void FinalizePacket();

	void MergePacketIntoState(const FEllicTelemetryPacket& Packet);
	void RecomputeDerivedState();
	void UpdateHudFromState();
	void FinishFireTransition(bool bNewFire, int64 NewFireCount);

	int64 ToEffectiveTimestamp(int64 RawTimestamp);
	void ResetTimestampTracking();

	FString RxBuffer;
	FEllicTelemetryStore Store;

	FEllicTelemetryPacket CurrentPacket;
	FEllicTelemetryState State;
	bool bPacketOpen = false;

	int64 LastRawTimestamp = 0;
	int64 LastEffectiveTimestamp = 0;
	int64 FirstEffectiveTimestamp = 0;
	int64 TimestampOffsetMs = 0;
	bool bHaveTimestamp = false;

	int32 CompletePackets = 0;
	int32 PartialPackets = 0;
	int32 BadLines = 0;
	int32 RawChunkCount = 0;
	int32 RawByteCount = 0;
	int32 LineCount = 0;
	FString LastLine;

	int64 LastFireCount = -1;
	bool bLastFire = false;

	FEllicPilotHudData CurrentHudData;
	bool bFirstChunkAfterConnect = true;
	bool bLinkLost = false;
};
