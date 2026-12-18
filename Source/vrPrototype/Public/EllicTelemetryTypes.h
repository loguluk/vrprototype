#pragma once

#include "CoreMinimal.h"
#include "EllicTelemetryTypes.generated.h"

/**
 * Записи протокола телеметрии ELLIC v3.3.
 *
 * Формат строк (текст, '\n' в конце):
 *   M,ts,raw,cont,delta,valDelta,mode,flags,leftWheelDelta,rightWheelDelta[,fire,fire_count]
 *   L,ts,online,state,traj,iq,vel,vbus,ibus,axisErr,motorErr,encErr,ctrlErr,tx,rx
 *   R,... (то же, что L)
 *   E,ts,<17 счётчиков>
 *   D,ts,<20 значений диагностики>
 *   C,ts,<7 счётчиков кадров L>,<7 счётчиков кадров R>
 *
 * Все значения, которые в прошивке печатаются как hex, здесь хранятся как int64.
 */

/** Строка M - вал, режим, тормоза, кнопка стрельбы. */
USTRUCT(BlueprintType)
struct FEllicMotionRecord
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 Timestamp = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	float RawAngle = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	float ContAngle = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	float Delta = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	float ValDelta = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	float LeftWheelDelta = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	float RightWheelDelta = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int32 Mode = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int32 Flags = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	bool bBrakeLeft = false;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	bool bBrakeRight = false;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	bool bInTurnZone = false;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	bool bFire = false;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 FireCount = 0;
};

/** Строка L или R - состояние одного ODrive. */
USTRUCT(BlueprintType)
struct FEllicWheelRecord
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 Timestamp = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	bool bOnline = false;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int32 State = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	bool bTrajectoryDone = false;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	float Iq = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	float Velocity = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	float BusVoltage = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	float BusCurrent = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 AxisError = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 MotorError = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 EncoderError = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 ControllerError = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int32 TxFrames = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int32 RxFrames = 0;
};

/** Строка E - счётчики событий за период. */
USTRUCT(BlueprintType)
struct FEllicErrorRecord
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 Timestamp = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 As5600 = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 LeftTxFail = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 RightTxFail = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 LeftStale = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 RightStale = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 LeftOffline = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 RightOffline = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 LeftAxis = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 RightAxis = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 LeftMotor = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 RightMotor = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 LeftEncoder = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 RightEncoder = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 LeftController = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 RightController = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 LeftBrakeGlitch = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 RightBrakeGlitch = 0;
};

/** Строка D - диагностика ESP32 и шины TWAI. */
USTRUCT(BlueprintType)
struct FEllicDiagRecord
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 Timestamp = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 UptimeSeconds = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int32 ResetReason = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 BootCount = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 PrevUptimeSeconds = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 LoopGapMaxUs = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 SendUs = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 AsReadMaxUs = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int32 TwaiState = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 Tec = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 Rec = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 RxMissed = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 ArbLost = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 BusError = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 TxFailedHw = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 BusOffRecoveries = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 AgeL = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 AgeR = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 CanStalls = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 AsRecoveries = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 BrakeGlitchMaxMs = 0;
};

/** Строка C - число CAN-кадров ODrive каждого типа за период. */
USTRUCT(BlueprintType)
struct FEllicFrameCounts
{
	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 Timestamp = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int32 LeftHeartbeat = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int32 LeftMotorError = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int32 LeftEncoderError = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int32 LeftEstimates = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int32 LeftIq = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int32 LeftBusVoltageCurrent = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int32 LeftControllerError = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int32 RightHeartbeat = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int32 RightMotorError = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int32 RightEncoderError = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int32 RightEstimates = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int32 RightIq = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int32 RightBusVoltageCurrent = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int32 RightControllerError = 0;
};

/** Один пакет телеметрии: записи M/L/R/E/D/C с одинаковым ts. */
USTRUCT(BlueprintType)
struct FEllicTelemetryPacket
{
	GENERATED_BODY()

	/** Эффективное время в мс (с компенсацией перезапуска ESP32). */
	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 Timestamp = 0;

	/** Сырой millis() из прошивки. */
	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 RawTimestamp = 0;

	/** Время от первого пакета сессии, сек. */
	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	double SessionTimeSeconds = 0.0;

	/** true, если пришли все шесть записей. */
	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	bool bComplete = false;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	bool bHasMotion = false;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	bool bHasLeft = false;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	bool bHasRight = false;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	bool bHasErrors = false;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	bool bHasDiag = false;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	bool bHasFrames = false;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	FEllicMotionRecord Motion;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	FEllicWheelRecord Left;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	FEllicWheelRecord Right;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	FEllicErrorRecord Errors;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	FEllicDiagRecord Diag;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	FEllicFrameCounts Frames;
};

/** Последнее известное состояние всех каналов (склеенное из пакетов). */
USTRUCT(BlueprintType)
struct FEllicTelemetryState
{	GENERATED_BODY()

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	bool bHasEverReceived = false;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 LastPacketTimestamp = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	double LastPacketSessionTime = 0.0;

	/** FPlatformTime::Seconds() момента последнего пакета. */
	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	double LastPacketRealTime = 0.0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	float AgeSeconds = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	bool bStale = true;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	bool bHasMotion = false;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	bool bHasLeft = false;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	bool bHasRight = false;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	bool bHasErrors = false;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	bool bHasDiag = false;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	bool bHasFrames = false;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	FEllicMotionRecord Motion;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	FEllicWheelRecord Left;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	FEllicWheelRecord Right;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	FEllicErrorRecord Errors;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	FEllicDiagRecord Diag;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	FEllicFrameCounts Frames;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	float BatteryVoltage = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	float TotalCurrent = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	float TotalPowerWatts = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	bool bAnyMotorError = false;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	bool bSystemReady = false;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	bool bFiring = false;
};

/**
 * "Чистый" снимок для датчиков и текста: только нужные значения M/L/R
 * без сырых BLE-чанков и без диагностических записей.
 */
USTRUCT(BlueprintType)
struct FEllicCleanTelemetry
{
	GENERATED_BODY()

	/** true, если хоть один пакет уже был получен. */
	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	bool bValid = false;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	bool bStale = true;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	float AgeSeconds = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 Timestamp = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	float RawAngle = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	float ContAngle = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	float Delta = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	float ValDelta = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int32 Mode = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int32 Flags = 0;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	bool bBrakeLeft = false;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	bool bBrakeRight = false;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	bool bInTurnZone = false;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	bool bFire = false;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	int64 FireCount = 0;

	/** Обороты ODrive, об/с. */
	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	float LeftVelocity = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	float RightVelocity = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	float LeftCurrent = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	float RightCurrent = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	float BatteryVoltage = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	float TotalPowerWatts = 0.0f;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	bool bLeftOnline = false;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	bool bRightOnline = false;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	bool bAnyMotorError = false;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Telemetry")
	bool bSystemReady = false;
};
