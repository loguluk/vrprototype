#pragma once

#include "CoreMinimal.h"

// Порт логики EllicBleTelemetryBrowser.html: протокол v3.3,
// строки M / L / R / E / D / C.

enum class EEllicKind : uint8
{
	Num,   // линия
	Enum,  // дорожка со ступенями (0..Max)
	Bin,   // дорожка 0/1
	Err,   // дорожка, ненулевое значение = ошибка (hex)
	Ok,    // дорожка, ноль = плохо
	Cnt    // счётчик событий в пакете (график ошибок)
};

struct FEllicVarDef
{
	FName Id;
	FString Name;
	int32 Group = 0;   // 0 вал/движение, 1 левое колесо, 2 правое колесо, 3 ошибки
	EEllicKind Kind = EEllicKind::Num;
	int32 Max = 1;
	bool bInt = false;
	bool bHex = false;
};

struct FEllicColumn
{
	double T = 0.0;      // секунды от начала записи
	double EffTs = 0.0;  // мс с учётом перезагрузок ESP32
	TArray<double> V;    // индекс = индекс в Vars; NaN = значения нет
};

struct FEllicErrChart
{
	FString Title;
	TArray<FName> Ids;
	TArray<FString> Names;
};

class FEllicTelemetryStore
{
public:
	static constexpr double PeriodMs = 200.0;   // период пакетов прошивки
	static constexpr int32 MaxColumns = 40000;  // ~2.2 часа при 5 пакетах/с

	FEllicTelemetryStore();

	void Reset();

	/** Разбирает одну строку. false, если строка невалидна (увеличивает BadLines). */
	bool FeedLine(const FString& Line);

	int32 IndexOf(FName Id) const
	{
		const int32* P = IdToIndex.Find(Id);
		return P ? *P : INDEX_NONE;
	}

	TArray<FEllicVarDef> Vars;
	TArray<FEllicErrChart> ErrCharts;
	TArray<FEllicColumn> Cols;
	TArray<double> Latest;
	int32 BadLines = 0;

private:
	void AddVar(const FString& Id, const FString& Name, int32 Group, EEllicKind Kind,
		int32 Max = 1, bool bInt = false, bool bHex = false);

	TMap<FName, int32> IdToIndex;

	double Offset = 0.0;
	double LastRawTs = 0.0;
	double LastEff = 0.0;
	double T0 = 0.0;
	bool bHaveLast = false;
	bool bHaveT0 = false;
};
