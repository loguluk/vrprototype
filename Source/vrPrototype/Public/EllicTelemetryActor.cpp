#include "EllicTelemetryActor.h"

#include "HAL/PlatformTime.h"
#include "Misc/FileHelper.h"

namespace
{
	constexpr int64 TelemetryPeriodMs = 200;

	bool ParseNumber(const FString& S, double& Out)
	{
		if (S.IsEmpty() || !S.IsNumeric())
		{
			return false;
		}

		Out = FCString::Atod(*S);
		return FMath::IsFinite(Out);
	}

	bool ParseInt64(const FString& S, int64& Out)
	{
		double Value = 0.0;
		if (!ParseNumber(S, Value))
		{
			return false;
		}

		Out = static_cast<int64>(Value);
		return true;
	}

	bool ParseHex64(const FString& S, int64& Out)
	{
		if (S.IsEmpty())
		{
			return false;
		}

		for (const TCHAR C : S)
		{
			if (!FChar::IsHexDigit(C))
			{
				return false;
			}
		}

		Out = static_cast<int64>(FCString::Strtoui64(*S, nullptr, 16));
		return true;
	}

	bool ParseFlag(const FString& S, bool& bOut)
	{
		double Value = 0.0;
		if (!ParseNumber(S, Value))
		{
			return false;
		}

		bOut = Value != 0.0;
		return true;
	}

	bool ParseInt32(const FString& S, int32& Out)
	{
		double Value = 0.0;
		if (!ParseNumber(S, Value))
		{
			return false;
		}

		Out = static_cast<int32>(Value);
		return true;
	}

	int32 CountFields(const FString& Line)
	{
		int32 Count = 1;
		for (const TCHAR C : Line)
		{
			if (C == ',')
			{
				++Count;
			}
		}
		return Count;
	}

	/** Быстрая проверка: похоже ли это на одну целую запись протокола. */
	bool IsPlausibleRecord(const FString& Line)
	{
		if (Line.Len() < 3 || Line[1] != ',')
		{
			return false;
		}

		const int32 Count = CountFields(Line);
		switch (Line[0])
		{
		case 'M': return Count == 10 || Count == 12;
		case 'L':
		case 'R': return Count == 15;
		case 'E': return Count == 17 || Count == 19;
		case 'D': return Count == 19 || Count == 21 || Count == 22;
		case 'C': return Count == 16;
		default: return false;
		}
	}

	/**
	 * Потерянный BLE-чанк может склеить две записи в одну строку:
	 * "D,15400M,154206,...". Режем такую строку по началам записей.
	 */
	bool SplitAtRecordStarts(const FString& Line, TArray<FString>& OutParts)
	{
		TArray<int32> Starts;
		for (int32 i = 1; i + 1 < Line.Len(); ++i)
		{
			const TCHAR C = Line[i];
			if ((C == 'M' || C == 'L' || C == 'R' || C == 'E' || C == 'D' || C == 'C') &&
				Line[i + 1] == ',')
			{
				Starts.Add(i);
			}
		}

		if (Starts.Num() == 0)
		{
			return false;
		}

		int32 Prev = 0;
		for (const int32 Start : Starts)
		{
			OutParts.Add(Line.Mid(Prev, Start - Prev));
			Prev = Start;
		}
		OutParts.Add(Line.Mid(Prev));
		return true;
	}
}

AEllicTelemetryActor::AEllicTelemetryActor()
{
	PrimaryActorTick.bCanEverTick = false;
}

void AEllicTelemetryActor::FeedBleBytes(const TArray<uint8>& RawBytes)
{
	if (RawBytes.Num() == 0)
	{
		return;
	}

	// Протокол текстовый и ASCII. Не используем UTF8_TO_TCHAR на каждом чанке:
	// чанк BLE может разрезать многобайтовый символ, а для ASCII это лишнее.
	FString Chunk;
	Chunk.Reserve(RawBytes.Num());
	for (const uint8 Byte : RawBytes)
	{
		Chunk.AppendChar(static_cast<TCHAR>(Byte));
	}

	FeedBleString(Chunk);
}

void AEllicTelemetryActor::FeedBleString(const FString& RawString)
{
	if (RawString.IsEmpty())
	{
		return;
	}

	OnTelemetryRawReceived.Broadcast(RawString);
	++RawChunkCount;
	RawByteCount += RawString.Len();
	RxBuffer += RawString;

	// После подключения отбрасываем хвост до первого '\n': первая строка
	// могла начаться в середине пакета.
	if (bFirstChunkAfterConnect)
	{
		int32 FirstNewlinePos = INDEX_NONE;
		if (RxBuffer.FindChar('\n', FirstNewlinePos))
		{
			RxBuffer = RxBuffer.Mid(FirstNewlinePos + 1);
			bFirstChunkAfterConnect = false;
		}
		else
		{
			// Защита от мусора без переводов строк.
			if (RxBuffer.Len() > 4096)
			{
				RxBuffer.Reset();
			}
			return;
		}
	}

	int32 Pos = INDEX_NONE;
	while (RxBuffer.FindChar('\n', Pos))
	{
		FString Line = RxBuffer.Left(Pos);
		RxBuffer = RxBuffer.Mid(Pos + 1);

		Line.TrimStartAndEndInline();
		if (!Line.IsEmpty() && !Line.StartsWith(TEXT("#")))
		{
			++LineCount;
			LastLine = Line.Left(200);
			ProcessLine(Line);
		}
	}

	// Если строка не пришла целиком (потерян чанк), не даём буферу расти вечно.
	if (RxBuffer.Len() > 16384)
	{
		RxBuffer.Reset();
	}
}

void AEllicTelemetryActor::FeedTelemetryText(const FString& Text)
{
	if (Text.IsEmpty())
	{
		return;
	}

	// Файл начинается с начала строки, поэтому не отбрасываем первую строку.
	bFirstChunkAfterConnect = false;

	TArray<FString> Lines;
	Text.ParseIntoArray(Lines, TEXT("\n"), false);
	for (FString Line : Lines)
	{
		Line.TrimStartAndEndInline();
		if (!Line.IsEmpty() && !Line.StartsWith(TEXT("#")))
		{
			++LineCount;
			LastLine = Line.Left(200);
			ProcessLine(Line);
		}
	}
}

bool AEllicTelemetryActor::FeedTelemetryFile(const FString& FilePath)
{
	FString Text;
	if (!FFileHelper::LoadFileToString(Text, *FilePath))
	{
		return false;
	}

	FeedTelemetryText(Text);
	return true;
}

void AEllicTelemetryActor::ResetTelemetry()
{
	RxBuffer.Reset();
	Store.Reset();

	CurrentPacket = FEllicTelemetryPacket();
	State = FEllicTelemetryState();
	bPacketOpen = false;

	ResetTimestampTracking();
	CompletePackets = 0;
	PartialPackets = 0;
	BadLines = 0;
	RawChunkCount = 0;
	RawByteCount = 0;
	LineCount = 0;
	LastLine.Reset();
	LastFireCount = -1;
	bLastFire = false;

	CurrentHudData = FEllicPilotHudData();
	bFirstChunkAfterConnect = true;
	bLinkLost = false;
}

void AEllicTelemetryActor::NotifyConnectionLost()
{
	RxBuffer.Reset();
	bFirstChunkAfterConnect = true;

	// Недособранный пакет не публикуем: данные в нём заведомо неполные.
	bPacketOpen = false;
	CurrentPacket = FEllicTelemetryPacket();

	State.bStale = true;
	State.AgeSeconds = 0.0f;
	bLinkLost = true;
}

void AEllicTelemetryActor::ResetTimestampTracking()
{
	LastRawTimestamp = 0;
	LastEffectiveTimestamp = 0;
	FirstEffectiveTimestamp = 0;
	TimestampOffsetMs = 0;
	bHaveTimestamp = false;
}

int64 AEllicTelemetryActor::ToEffectiveTimestamp(int64 RawTimestamp)
{
	// ESP32 перезагрузился или millis() переполнился: продолжаем ось времени
	// без разрыва, как это делает браузерный просмотрщик.
	if (bHaveTimestamp && RawTimestamp < LastRawTimestamp)
	{
		TimestampOffsetMs = LastEffectiveTimestamp + TelemetryPeriodMs - RawTimestamp;
	}

	LastRawTimestamp = RawTimestamp;
	const int64 Effective = RawTimestamp + TimestampOffsetMs;
	LastEffectiveTimestamp = Effective;

	if (!bHaveTimestamp)
	{
		FirstEffectiveTimestamp = Effective;
		bHaveTimestamp = true;
	}

	return Effective;
}

void AEllicTelemetryActor::EnsurePacketFor(int64 RawTimestamp)
{
	const int64 Effective = ToEffectiveTimestamp(RawTimestamp);

	if (bPacketOpen && CurrentPacket.Timestamp == Effective)
	{
		return;
	}

	// Пришёл пакет с новым ts - закрываем предыдущий (даже если он неполный).
	FinalizePacket();

	CurrentPacket = FEllicTelemetryPacket();
	CurrentPacket.Timestamp = Effective;
	CurrentPacket.RawTimestamp = RawTimestamp;
	CurrentPacket.SessionTimeSeconds = (Effective - FirstEffectiveTimestamp) / 1000.0;
	bPacketOpen = true;
}

void AEllicTelemetryActor::ApplyMotion(const FEllicMotionRecord& Record)
{
	EnsurePacketFor(Record.Timestamp);
	CurrentPacket.Motion = Record;
	CurrentPacket.bHasMotion = true;

	// Старое событие для существующих блюпринтов.
	FEllicMotionData LegacyData;
	LegacyData.Timestamp = Record.Timestamp;
	LegacyData.RawAngle = Record.RawAngle;
	LegacyData.ContAngle = Record.ContAngle;
	LegacyData.Speed = Record.Delta;
	LegacyData.Mode = Record.Mode;
	LegacyData.bBrakeLeft = Record.bBrakeLeft;
	LegacyData.bBrakeRight = Record.bBrakeRight;
	OnMotionDataReceived.Broadcast(LegacyData);

	FinishFireTransition(Record.bFire, Record.FireCount);

	if (CurrentPacket.bComplete)
	{
		FinalizePacket();
	}
}

void AEllicTelemetryActor::ApplyWheel(bool bLeft, const FEllicWheelRecord& Record)
{
	EnsurePacketFor(Record.Timestamp);

	if (bLeft)
	{
		CurrentPacket.Left = Record;
		CurrentPacket.bHasLeft = true;
	}
	else
	{
		CurrentPacket.Right = Record;
		CurrentPacket.bHasRight = true;
	}

	if (CurrentPacket.bComplete)
	{
		FinalizePacket();
	}
}

void AEllicTelemetryActor::ApplyErrors(const FEllicErrorRecord& Record)
{
	EnsurePacketFor(Record.Timestamp);
	CurrentPacket.Errors = Record;
	CurrentPacket.bHasErrors = true;

	if (CurrentPacket.bComplete)
	{
		FinalizePacket();
	}
}

void AEllicTelemetryActor::ApplyDiag(const FEllicDiagRecord& Record)
{
	EnsurePacketFor(Record.Timestamp);
	CurrentPacket.Diag = Record;
	CurrentPacket.bHasDiag = true;

	if (CurrentPacket.bComplete)
	{
		FinalizePacket();
	}
}

void AEllicTelemetryActor::ApplyFrames(const FEllicFrameCounts& Record)
{
	EnsurePacketFor(Record.Timestamp);
	CurrentPacket.Frames = Record;
	CurrentPacket.bHasFrames = true;

	if (CurrentPacket.bComplete)
	{
		FinalizePacket();
	}
}

void AEllicTelemetryActor::FinalizePacket()
{
	if (!bPacketOpen)
	{
		return;
	}

	CurrentPacket.bComplete =
		CurrentPacket.bHasMotion &&
		CurrentPacket.bHasLeft &&
		CurrentPacket.bHasRight &&
		CurrentPacket.bHasErrors &&
		CurrentPacket.bHasDiag &&
		CurrentPacket.bHasFrames;

	const bool bComplete = CurrentPacket.bComplete;
	MergePacketIntoState(CurrentPacket);

	if (bComplete)
	{
		++CompletePackets;
	}
	else
	{
		++PartialPackets;
	}

	OnTelemetryPacketReceived.Broadcast(CurrentPacket);
	OnTelemetryStateReceived.Broadcast(GetTelemetryState());

	const FEllicCleanTelemetry Clean = GetCleanTelemetry();
	OnCleanTelemetryReceived.Broadcast(Clean);
	OnCleanTelemetryStringReceived.Broadcast(GetCleanTelemetryString());

	if (bComplete)
	{
		UpdateHudFromState();
	}

	bPacketOpen = false;
}

void AEllicTelemetryActor::MergePacketIntoState(const FEllicTelemetryPacket& Packet)
{
	if (Packet.bHasMotion)
	{
		State.Motion = Packet.Motion;
		State.bHasMotion = true;
	}
	if (Packet.bHasLeft)
	{
		State.Left = Packet.Left;
		State.bHasLeft = true;
	}
	if (Packet.bHasRight)
	{
		State.Right = Packet.Right;
		State.bHasRight = true;
	}
	if (Packet.bHasErrors)
	{
		State.Errors = Packet.Errors;
		State.bHasErrors = true;
	}
	if (Packet.bHasDiag)
	{
		State.Diag = Packet.Diag;
		State.bHasDiag = true;
	}
	if (Packet.bHasFrames)
	{
		State.Frames = Packet.Frames;
		State.bHasFrames = true;
	}

	State.LastPacketTimestamp = Packet.Timestamp;
	State.LastPacketSessionTime = Packet.SessionTimeSeconds;
	State.LastPacketRealTime = FPlatformTime::Seconds();
	State.bHasEverReceived = true;
	State.AgeSeconds = 0.0f;
	State.bStale = false;
	bLinkLost = false;

	RecomputeDerivedState();
}

void AEllicTelemetryActor::RecomputeDerivedState()
{
	const bool bLeftOnline = State.bHasLeft && State.Left.bOnline;
	const bool bRightOnline = State.bHasRight && State.Right.bOnline;

	if (bLeftOnline && bRightOnline)
	{
		State.BatteryVoltage = (State.Left.BusVoltage + State.Right.BusVoltage) * 0.5f;
	}
	else if (bLeftOnline)
	{
		State.BatteryVoltage = State.Left.BusVoltage;
	}
	else if (bRightOnline)
	{
		State.BatteryVoltage = State.Right.BusVoltage;
	}
	else
	{
		State.BatteryVoltage = 0.0f;
	}

	State.TotalCurrent =
		(bLeftOnline ? State.Left.BusCurrent : 0.0f) +
		(bRightOnline ? State.Right.BusCurrent : 0.0f);
	State.TotalPowerWatts = State.BatteryVoltage * State.TotalCurrent;

	State.bAnyMotorError =
		(State.bHasLeft && (State.Left.AxisError != 0 || State.Left.MotorError != 0 ||
			State.Left.EncoderError != 0 || State.Left.ControllerError != 0)) ||
		(State.bHasRight && (State.Right.AxisError != 0 || State.Right.MotorError != 0 ||
			State.Right.EncoderError != 0 || State.Right.ControllerError != 0));

	const bool bLeftReady = !bLeftOnline || State.Left.State == 8;
	const bool bRightReady = !bRightOnline || State.Right.State == 8;
	State.bSystemReady = (bLeftOnline || bRightOnline) && bLeftReady && bRightReady;

	State.bFiring = State.bHasMotion && State.Motion.bFire;
}

void AEllicTelemetryActor::FinishFireTransition(bool bNewFire, int64 NewFireCount)
{
	const bool bFireRising = bNewFire && !bLastFire;
	const bool bCountRising = LastFireCount >= 0 && NewFireCount > LastFireCount;

	bLastFire = bNewFire;
	LastFireCount = NewFireCount;

	if (!bFireRising && !bCountRising)
	{
		return;
	}

	State.Motion = CurrentPacket.Motion;
	State.bHasMotion = true;
	State.bFiring = true;
	State.LastPacketTimestamp = CurrentPacket.Timestamp;
	State.LastPacketSessionTime = CurrentPacket.SessionTimeSeconds;
	State.LastPacketRealTime = FPlatformTime::Seconds();
	State.bHasEverReceived = true;
	bLinkLost = false;
	RecomputeDerivedState();

	OnFireEvent.Broadcast(State.Motion);
	OnTelemetryStateReceived.Broadcast(GetTelemetryState());
	OnCleanTelemetryReceived.Broadcast(GetCleanTelemetry());
	OnCleanTelemetryStringReceived.Broadcast(GetCleanTelemetryString());
	UpdateHudFromState();
}

void AEllicTelemetryActor::UpdateHudFromState()
{
	const FEllicMotionRecord& Motion = State.Motion;

	CurrentHudData.RawAngle = Motion.RawAngle;
	CurrentHudData.ContAngle = Motion.ContAngle;
	CurrentHudData.Mode = Motion.Mode;
	CurrentHudData.Flags = Motion.Flags;
	CurrentHudData.bInTurnZone = Motion.bInTurnZone;
	CurrentHudData.FireCount = static_cast<int32>(Motion.FireCount);
	CurrentHudData.bIsFiring = State.bFiring;

	CurrentHudData.LeftVbus = (State.bHasLeft && State.Left.bOnline) ? State.Left.BusVoltage : 0.0f;
	CurrentHudData.RightVbus = (State.bHasRight && State.Right.bOnline) ? State.Right.BusVoltage : 0.0f;
	CurrentHudData.BatteryVoltage = State.BatteryVoltage;
	CurrentHudData.TotalPowerWatts = State.TotalPowerWatts;
	CurrentHudData.bSystemReady = State.bSystemReady;
	CurrentHudData.bHasError = State.bAnyMotorError;

	OnPilotHudDataReceived.Broadcast(CurrentHudData);
}

FEllicTelemetryState AEllicTelemetryActor::GetTelemetryState() const
{
	FEllicTelemetryState Result = State;

	if (Result.bHasEverReceived)
	{
		Result.AgeSeconds = FMath::Max(0.0f, static_cast<float>(
			FPlatformTime::Seconds() - Result.LastPacketRealTime));
		Result.bStale = bLinkLost || Result.AgeSeconds > StaleTimeoutSeconds;
	}
	else
	{
		Result.AgeSeconds = 0.0f;
		Result.bStale = true;
	}

	return Result;
}

FEllicCleanTelemetry AEllicTelemetryActor::GetCleanTelemetry() const
{
	const FEllicTelemetryState S = GetTelemetryState();

	FEllicCleanTelemetry C;
	C.bValid = S.bHasEverReceived;
	C.bStale = S.bStale;
	C.AgeSeconds = S.AgeSeconds;
	C.Timestamp = S.LastPacketTimestamp;

	if (S.bHasMotion)
	{
		C.RawAngle = S.Motion.RawAngle;
		C.ContAngle = S.Motion.ContAngle;
		C.Delta = S.Motion.Delta;
		C.ValDelta = S.Motion.ValDelta;
		C.Mode = S.Motion.Mode;
		C.Flags = S.Motion.Flags;
		C.bBrakeLeft = S.Motion.bBrakeLeft;
		C.bBrakeRight = S.Motion.bBrakeRight;
		C.bInTurnZone = S.Motion.bInTurnZone;
		C.bFire = S.Motion.bFire;
		C.FireCount = S.Motion.FireCount;
	}

	if (S.bHasLeft)
	{
		C.LeftVelocity = S.Left.Velocity;
		C.LeftCurrent = S.Left.BusCurrent;
		C.bLeftOnline = S.Left.bOnline;
	}

	if (S.bHasRight)
	{
		C.RightVelocity = S.Right.Velocity;
		C.RightCurrent = S.Right.BusCurrent;
		C.bRightOnline = S.Right.bOnline;
	}

	C.BatteryVoltage = S.BatteryVoltage;
	C.TotalPowerWatts = S.TotalPowerWatts;
	C.bAnyMotorError = S.bAnyMotorError;
	C.bSystemReady = S.bSystemReady;

	return C;
}

FString AEllicTelemetryActor::GetCleanTelemetryString() const
{
	const FEllicCleanTelemetry C = GetCleanTelemetry();
	if (!C.bValid)
	{
		return TEXT("TELEMETRY: no data");
	}

	return FString::Printf(
		TEXT("raw %.1f  cont %.1f  d %.2f  mode %d  L %.2f  R %.2f  %.1fV  %.0fW  br %d%d  fire %d%s"),
		C.RawAngle, C.ContAngle, C.Delta, C.Mode,
		C.LeftVelocity, C.RightVelocity,
		C.BatteryVoltage, C.TotalPowerWatts,
		C.bBrakeLeft ? 1 : 0, C.bBrakeRight ? 1 : 0,
		C.bFire ? 1 : 0,
		C.bStale ? TEXT("  [STALE]") : TEXT(""));
}

FText AEllicTelemetryActor::GetCleanText() const
{
	return FText::FromString(GetCleanTelemetryString());
}

FString AEllicTelemetryActor::GetTelemetryDebugString() const
{
	const FEllicTelemetryState S = GetTelemetryState();
	return FString::Printf(
		TEXT("chunks=%d bytes=%d lines=%d bad=%d pkt=%d part=%d valid=%d motion=%d raw=%.1f stale=%d last=%s"),
		RawChunkCount, RawByteCount, LineCount, BadLines, CompletePackets, PartialPackets,
		S.bHasEverReceived ? 1 : 0, S.bHasMotion ? 1 : 0, S.Motion.RawAngle, S.bStale ? 1 : 0,
		*LastLine.Left(80));
}

bool AEllicTelemetryActor::IsTelemetryStale() const
{
	return GetTelemetryState().bStale;
}

float AEllicTelemetryActor::GetTelemetryAgeSeconds() const
{
	return GetTelemetryState().AgeSeconds;
}

void AEllicTelemetryActor::ProcessLine(const FString& Line)
{
	// Если BLE потерял кусок, две записи могли склеиться в одну строку.
	// Пробуем разрезать её по началам M/L/R/E/D/C и разобрать целые части.
	if (!IsPlausibleRecord(Line))
	{
		TArray<FString> Parts;
		if (SplitAtRecordStarts(Line, Parts))
		{
			++BadLines;
			for (const FString& Part : Parts)
			{
				if (IsPlausibleRecord(Part))
				{
					ProcessLine(Part);
				}
			}
			return;
		}
	}

	// Историю графиков кормим тем же парсером, что и раньше. Ошибки считаем
	// здесь, чтобы не зависеть от внутреннего счётчика Store.
	Store.FeedLine(Line);

	TArray<FString> Fields;
	Line.ParseIntoArray(Fields, TEXT(","), false);
	if (Fields.Num() < 2)
	{
		++BadLines;
		return;
	}

	const FString& Type = Fields[0];

	if (Type == TEXT("M"))
	{
		// 10 полей - прошивка без кнопки стрельбы, 12 - с fire/fire_count.
		if (Fields.Num() != 10 && Fields.Num() != 12)
		{
			++BadLines;
			return;
		}

		FEllicMotionRecord Record;
		double Values[8] = {};
		if (!ParseInt64(Fields[1], Record.Timestamp))
		{
			++BadLines;
			return;
		}
		for (int32 i = 0; i < 8; ++i)
		{
			if (!ParseNumber(Fields[2 + i], Values[i]))
			{
				++BadLines;
				return;
			}
		}

		Record.RawAngle = static_cast<float>(Values[0]);
		Record.ContAngle = static_cast<float>(Values[1]);
		Record.Delta = static_cast<float>(Values[2]);
		Record.ValDelta = static_cast<float>(Values[3]);
		Record.Mode = static_cast<int32>(Values[4]);
		Record.Flags = static_cast<int32>(Values[5]);
		Record.bBrakeLeft = (Record.Flags & 1) != 0;
		Record.bBrakeRight = (Record.Flags & 2) != 0;
		Record.bInTurnZone = (Record.Flags & 4) != 0;
		Record.LeftWheelDelta = static_cast<float>(Values[6]);
		Record.RightWheelDelta = static_cast<float>(Values[7]);

		if (Fields.Num() == 12)
		{
			if (!ParseFlag(Fields[10], Record.bFire) ||
				!ParseInt64(Fields[11], Record.FireCount))
			{
				++BadLines;
				return;
			}
		}

		ApplyMotion(Record);
		return;
	}

	if (Type == TEXT("L") || Type == TEXT("R"))
	{
		// L,ts,online,state,traj,iq,vel,vbus,ibus,axisErr,motorErr,encErr,ctrlErr,tx,rx
		if (Fields.Num() != 15)
		{
			++BadLines;
			return;
		}

		FEllicWheelRecord Record;
		double Numeric[9] = {};
		if (!ParseInt64(Fields[1], Record.Timestamp))
		{
			++BadLines;
			return;
		}

		const int32 NumericIndices[] = { 2, 3, 4, 5, 6, 7, 8, 13, 14 };
		for (int32 i = 0; i < 9; ++i)
		{
			if (!ParseNumber(Fields[NumericIndices[i]], Numeric[i]))
			{
				++BadLines;
				return;
			}
		}

		Record.bOnline = Numeric[0] != 0.0;
		Record.State = static_cast<int32>(Numeric[1]);
		Record.bTrajectoryDone = Numeric[2] != 0.0;
		Record.Iq = static_cast<float>(Numeric[3]);
		Record.Velocity = static_cast<float>(Numeric[4]);
		Record.BusVoltage = static_cast<float>(Numeric[5]);
		Record.BusCurrent = static_cast<float>(Numeric[6]);
		Record.TxFrames = static_cast<int32>(Numeric[7]);
		Record.RxFrames = static_cast<int32>(Numeric[8]);

		if (!ParseHex64(Fields[9], Record.AxisError) ||
			!ParseHex64(Fields[10], Record.MotorError) ||
			!ParseHex64(Fields[11], Record.EncoderError) ||
			!ParseHex64(Fields[12], Record.ControllerError))
		{
			++BadLines;
			return;
		}

		ApplyWheel(Type == TEXT("L"), Record);
		return;
	}

	if (Type == TEXT("E"))
	{
		// E,ts + 15 счётчиков (v3) или + 17 счётчиков (v3.3, с тормозами).
		if (Fields.Num() != 17 && Fields.Num() != 19)
		{
			++BadLines;
			return;
		}

		FEllicErrorRecord Record;
		if (!ParseInt64(Fields[1], Record.Timestamp))
		{
			++BadLines;
			return;
		}

		int64 Values[17] = {};
		const int32 Count = Fields.Num() - 2;
		for (int32 i = 0; i < Count; ++i)
		{
			if (!ParseInt64(Fields[2 + i], Values[i]))
			{
				++BadLines;
				return;
			}
		}

		Record.As5600 = Values[0];
		Record.LeftTxFail = Values[1];
		Record.RightTxFail = Values[2];
		Record.LeftStale = Values[3];
		Record.RightStale = Values[4];
		Record.LeftOffline = Values[5];
		Record.RightOffline = Values[6];
		Record.LeftAxis = Values[7];
		Record.RightAxis = Values[8];
		Record.LeftMotor = Values[9];
		Record.RightMotor = Values[10];
		Record.LeftEncoder = Values[11];
		Record.RightEncoder = Values[12];
		Record.LeftController = Values[13];
		Record.RightController = Values[14];
		Record.LeftBrakeGlitch = Values[15];
		Record.RightBrakeGlitch = Values[16];

		ApplyErrors(Record);
		return;
	}

	if (Type == TEXT("D"))
	{
		// 19 полей - до v3.2; 21 - v3.2; 22 - v3.3 (brkMax).
		if (Fields.Num() != 19 && Fields.Num() != 21 && Fields.Num() != 22)
		{
			++BadLines;
			return;
		}

		FEllicDiagRecord Record;
		if (!ParseInt64(Fields[1], Record.Timestamp))
		{
			++BadLines;
			return;
		}

		int64 Values[20] = {};
		const int32 Count = Fields.Num() - 2;
		for (int32 i = 0; i < Count; ++i)
		{
			if (!ParseInt64(Fields[2 + i], Values[i]))
			{
				++BadLines;
				return;
			}
		}

		Record.UptimeSeconds = Values[0];
		Record.ResetReason = static_cast<int32>(Values[1]);
		Record.BootCount = Values[2];
		Record.PrevUptimeSeconds = Values[3];
		Record.LoopGapMaxUs = Values[4];
		Record.SendUs = Values[5];
		Record.AsReadMaxUs = Values[6];
		Record.TwaiState = static_cast<int32>(Values[7]);
		Record.Tec = Values[8];
		Record.Rec = Values[9];
		Record.RxMissed = Values[10];
		Record.ArbLost = Values[11];
		Record.BusError = Values[12];
		Record.TxFailedHw = Values[13];
		Record.BusOffRecoveries = Values[14];
		Record.AgeL = Values[15];
		Record.AgeR = Values[16];
		Record.CanStalls = Values[17];
		Record.AsRecoveries = Values[18];
		Record.BrakeGlitchMaxMs = Values[19];

		ApplyDiag(Record);
		return;
	}

	if (Type == TEXT("C"))
	{
		// C,ts + 7 счётчиков L + 7 счётчиков R.
		if (Fields.Num() != 16)
		{
			++BadLines;
			return;
		}

		FEllicFrameCounts Record;
		if (!ParseInt64(Fields[1], Record.Timestamp))
		{
			++BadLines;
			return;
		}

		int32 Values[14] = {};
		for (int32 i = 0; i < 14; ++i)
		{
			if (!ParseInt32(Fields[2 + i], Values[i]))
			{
				++BadLines;
				return;
			}
		}

		Record.LeftHeartbeat = Values[0];
		Record.LeftMotorError = Values[1];
		Record.LeftEncoderError = Values[2];
		Record.LeftEstimates = Values[3];
		Record.LeftIq = Values[4];
		Record.LeftBusVoltageCurrent = Values[5];
		Record.LeftControllerError = Values[6];
		Record.RightHeartbeat = Values[7];
		Record.RightMotorError = Values[8];
		Record.RightEncoderError = Values[9];
		Record.RightEstimates = Values[10];
		Record.RightIq = Values[11];
		Record.RightBusVoltageCurrent = Values[12];
		Record.RightControllerError = Values[13];

		ApplyFrames(Record);
		return;
	}

	++BadLines;
}
