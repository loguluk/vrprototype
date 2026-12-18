#include "EllicTelemetryStore.h"

#include <limits>

namespace
{
	const double NaNv = std::numeric_limits<double>::quiet_NaN();

	bool ToNum(const FString& S, double& Out)
	{
		if (S.IsEmpty() || !S.IsNumeric()) return false;
		if (S.Len() == 1 && !FChar::IsDigit(S[0])) return false;
		Out = FCString::Atod(*S);
		return FMath::IsFinite(Out);
	}

	bool ToHex(const FString& S, double& Out)
	{
		if (S.IsEmpty()) return false;
		for (const TCHAR C : S)
		{
			const bool bHex = (C >= '0' && C <= '9') || (C >= 'a' && C <= 'f') || (C >= 'A' && C <= 'F');
			if (!bHex) return false;
		}
		Out = static_cast<double>(FCString::Strtoui64(*S, nullptr, 16));
		return true;
	}

	// Порядок полей E после type,ts. v3.3 добавляет два счётчика тормозов.
	const TCHAR* EIds[] = {
		TEXT("e_as"),
		TEXT("e_Ltx"), TEXT("e_Rtx"),
		TEXT("e_Lstale"), TEXT("e_Rstale"),
		TEXT("e_Loff"), TEXT("e_Roff"),
		TEXT("e_Laxis"), TEXT("e_Raxis"),
		TEXT("e_Lmot"), TEXT("e_Rmot"),
		TEXT("e_Lenc"), TEXT("e_Renc"),
		TEXT("e_Lctrl"), TEXT("e_Rctrl"),
		TEXT("e_brkL"), TEXT("e_brkR")
	};

	// Порядок полей D после type,ts: 17 старых, затем e_stall/e_asRec (v3.2),
	// затем brkMax (v3.3).
	const TCHAR* DIds[] = {
		TEXT("uptime"), TEXT("reset"), TEXT("boots"), TEXT("prevUp"),
		TEXT("loopGap"), TEXT("sendUs"), TEXT("asMax"), TEXT("twai"),
		TEXT("tec"), TEXT("rec"), TEXT("e_rxMiss"), TEXT("e_arb"),
		TEXT("e_busErr"), TEXT("e_txHw"), TEXT("e_busOff"),
		TEXT("ageL"), TEXT("ageR"), TEXT("e_stall"), TEXT("e_asRec"),
		TEXT("brkMax")
	};

	// Порядок полей C после type,ts: 7 типов кадров L, затем 7 типов R.
	const TCHAR* CIds[] = {
		TEXT("cL_hb"), TEXT("cL_mot"), TEXT("cL_enc"), TEXT("cL_est"),
		TEXT("cL_iq"), TEXT("cL_vbus"), TEXT("cL_ctrl"),
		TEXT("cR_hb"), TEXT("cR_mot"), TEXT("cR_enc"), TEXT("cR_est"),
		TEXT("cR_iq"), TEXT("cR_vbus"), TEXT("cR_ctrl")
	};
}

void FEllicTelemetryStore::AddVar(const FString& Id, const FString& Name, int32 Group, EEllicKind Kind,
	int32 Max, bool bInt, bool bHex)
{
	FEllicVarDef D;
	D.Id = FName(*Id);
	D.Name = Name;
	D.Group = Group;
	D.Kind = Kind;
	D.Max = Max;
	D.bInt = bInt;
	D.bHex = bHex;
	IdToIndex.Add(D.Id, Vars.Num());
	Vars.Add(D);
}

FEllicTelemetryStore::FEllicTelemetryStore()
{
	using K = EEllicKind;

	// Порядок = порядок строк на экране
	AddVar(TEXT("raw"),      TEXT("raw, deg"),      0, K::Num);
	AddVar(TEXT("cont"),     TEXT("cont, deg"),     0, K::Num);
	AddVar(TEXT("delta"),    TEXT("delta, deg"),    0, K::Num);
	AddVar(TEXT("valDelta"), TEXT("valDelta, deg"), 0, K::Num);
	AddVar(TEXT("lwd"),      TEXT("leftWheelDelta"),  0, K::Num);
	AddVar(TEXT("rwd"),      TEXT("rightWheelDelta"), 0, K::Num);
	AddVar(TEXT("mode"),     TEXT("mode"),          0, K::Enum, 2);
	AddVar(TEXT("brakeL"),   TEXT("brake L"),       0, K::Bin);
	AddVar(TEXT("brakeR"),   TEXT("brake R"),       0, K::Bin);
	AddVar(TEXT("turn"),     TEXT("TURN_ZONE"),     0, K::Bin);
	AddVar(TEXT("fire"),     TEXT("fire"),          0, K::Bin);
	AddVar(TEXT("fireCount"), TEXT("fire_count"),   0, K::Num, 1, true);

	for (int32 W = 0; W < 2; ++W)
	{
		const FString S = (W == 0) ? TEXT("L") : TEXT("R");
		const int32 G = 1 + W;
		AddVar(S + TEXT("_iq"),   S + TEXT(" iq, A"),       G, K::Num);
		AddVar(S + TEXT("_vel"),  S + TEXT(" vel, rev/s"),  G, K::Num);
		AddVar(S + TEXT("_vbus"), S + TEXT(" vbus, V"),     G, K::Num);
		AddVar(S + TEXT("_ibus"), S + TEXT(" ibus, A"),     G, K::Num);
		AddVar(S + TEXT("_tx"),   S + TEXT(" tx, frames"),  G, K::Num, 1, true);
		AddVar(S + TEXT("_rx"),   S + TEXT(" rx, frames"),  G, K::Num, 1, true);
		AddVar(S + TEXT("_online"),   S + TEXT(" online"),   G, K::Ok);
		AddVar(S + TEXT("_state"),    S + TEXT(" state"),    G, K::Enum, 13);
		AddVar(S + TEXT("_traj"),     S + TEXT(" traj"),     G, K::Bin);
		AddVar(S + TEXT("_axisErr"),  S + TEXT(" axisErr"),  G, K::Err, 1, false, true);
		AddVar(S + TEXT("_motorErr"), S + TEXT(" motorErr"), G, K::Err, 1, false, true);
		AddVar(S + TEXT("_encErr"),   S + TEXT(" encErr"),   G, K::Err, 1, false, true);
		AddVar(S + TEXT("_ctrlErr"),  S + TEXT(" ctrlErr"),  G, K::Err, 1, false, true);
	}

	// D: диагностика ESP/TWAI (группа 4, график её пока не рисует).
	AddVar(TEXT("uptime"),  TEXT("uptime ESP, s"),       4, K::Num, 1, true);
	AddVar(TEXT("reset"),   TEXT("ESP reset reason"),    4, K::Enum, 15);
	AddVar(TEXT("boots"),   TEXT("ESP boot count"),      4, K::Num, 1, true);
	AddVar(TEXT("prevUp"),  TEXT("prev uptime, s"),      4, K::Num, 1, true);
	AddVar(TEXT("loopGap"), TEXT("loop max gap, us"),    4, K::Num, 1, true);
	AddVar(TEXT("sendUs"),  TEXT("packet send, us"),     4, K::Num, 1, true);
	AddVar(TEXT("asMax"),   TEXT("AS5600 read max, us"), 4, K::Num, 1, true);
	AddVar(TEXT("brkMax"),  TEXT("brake glitch max, ms"), 4, K::Num, 1, true);
	AddVar(TEXT("ageL"),    TEXT("L position age max, ms"), 4, K::Num, 1, true);
	AddVar(TEXT("ageR"),    TEXT("R position age max, ms"), 4, K::Num, 1, true);
	AddVar(TEXT("twai"),    TEXT("TWAI state"),          4, K::Enum, 3);
	AddVar(TEXT("tec"),     TEXT("TWAI TEC"),            4, K::Num, 1, true);
	AddVar(TEXT("rec"),     TEXT("TWAI REC"),            4, K::Num, 1, true);

	// C: число CAN-кадров ODrive каждого типа за период (группа 5).
	static const TCHAR* CTypes[] = { TEXT("hb"), TEXT("mot"), TEXT("enc"), TEXT("est"),
		TEXT("iq"), TEXT("vbus"), TEXT("ctrl") };
	for (int32 W = 0; W < 2; ++W)
	{
		const FString S = (W == 0) ? TEXT("L") : TEXT("R");
		for (const TCHAR* T : CTypes)
		{
			AddVar(FString::Printf(TEXT("c%s_%s"), *S, T),
				FString::Printf(TEXT("%s %s frames"), *S, T), 5, K::Num, 1, true);
		}
	}

	// E: счётчики событий (группа 3).
	static const TCHAR* EFields[][2] = {
		{ TEXT("e_as"),     TEXT("ERR AS5600") },
		{ TEXT("e_Ltx"),    TEXT("ERR L txFail") },  { TEXT("e_Rtx"),    TEXT("ERR R txFail") },
		{ TEXT("e_Lstale"), TEXT("ERR L stale") },   { TEXT("e_Rstale"), TEXT("ERR R stale") },
		{ TEXT("e_Loff"),   TEXT("ERR L offline") }, { TEXT("e_Roff"),   TEXT("ERR R offline") },
		{ TEXT("e_Laxis"),  TEXT("ERR L axis") },    { TEXT("e_Raxis"),  TEXT("ERR R axis") },
		{ TEXT("e_Lmot"),   TEXT("ERR L motor") },   { TEXT("e_Rmot"),   TEXT("ERR R motor") },
		{ TEXT("e_Lenc"),   TEXT("ERR L encoder") }, { TEXT("e_Renc"),   TEXT("ERR R encoder") },
		{ TEXT("e_Lctrl"),  TEXT("ERR L ctrl") },    { TEXT("e_Rctrl"),  TEXT("ERR R ctrl") },
		{ TEXT("e_brkL"),   TEXT("ERR brake L glitch") }, { TEXT("e_brkR"), TEXT("ERR brake R glitch") },
	};
	for (const auto& F : EFields)
	{
		AddVar(F[0], F[1], 3, K::Cnt, 1, true);
	}

	static const TCHAR* DErrFields[][2] = {
		{ TEXT("e_rxMiss"), TEXT("TWAI rxMissed") },
		{ TEXT("e_arb"),    TEXT("TWAI arbLost") },
		{ TEXT("e_busErr"), TEXT("TWAI busError") },
		{ TEXT("e_txHw"),   TEXT("TWAI txFailedHw") },
		{ TEXT("e_busOff"), TEXT("TWAI bus-off recoveries") },
		{ TEXT("e_stall"),  TEXT("position reset (loop gap / lost frames)") },
		{ TEXT("e_asRec"),  TEXT("I2C bus recoveries (AS5600)") },
	};
	for (const auto& F : DErrFields)
	{
		AddVar(F[0], F[1], 3, K::Cnt, 1, true);
	}

	auto AddChart = [this](const TCHAR* Title, std::initializer_list<const TCHAR*> Ids,
		std::initializer_list<const TCHAR*> Names)
	{
		FEllicErrChart C;
		C.Title = Title;
		for (const TCHAR* I : Ids) C.Ids.Add(FName(I));
		for (const TCHAR* N : Names) C.Names.Add(N);
		ErrCharts.Add(MoveTemp(C));
	};
	AddChart(TEXT("shaft and CAN"),
		{ TEXT("e_as"), TEXT("e_Ltx"), TEXT("e_Rtx"), TEXT("e_Lstale"), TEXT("e_Rstale"), TEXT("e_Loff"), TEXT("e_Roff") },
		{ TEXT("AS5600"), TEXT("L txFail"), TEXT("R txFail"), TEXT("L stale"), TEXT("R stale"), TEXT("L offline"), TEXT("R offline") });
	AddChart(TEXT("TWAI bus"),
		{ TEXT("e_rxMiss"), TEXT("e_arb"), TEXT("e_busErr"), TEXT("e_txHw"), TEXT("e_busOff") },
		{ TEXT("rxMissed"), TEXT("arbLost"), TEXT("busError"), TEXT("txFailedHw"), TEXT("bus-off recov") });
	AddChart(TEXT("stability"),
		{ TEXT("e_stall"), TEXT("e_asRec"), TEXT("e_as"), TEXT("e_brkL"), TEXT("e_brkR") },
		{ TEXT("position reset"), TEXT("I2C recoveries"), TEXT("AS5600 errors"), TEXT("brake L glitch"), TEXT("brake R glitch") });
	AddChart(TEXT("ODrive left"),
		{ TEXT("e_Laxis"), TEXT("e_Lmot"), TEXT("e_Lenc"), TEXT("e_Lctrl") },
		{ TEXT("axis"), TEXT("motor"), TEXT("encoder"), TEXT("ctrl") });
	AddChart(TEXT("ODrive right"),
		{ TEXT("e_Raxis"), TEXT("e_Rmot"), TEXT("e_Renc"), TEXT("e_Rctrl") },
		{ TEXT("axis"), TEXT("motor"), TEXT("encoder"), TEXT("ctrl") });

	Reset();
}

void FEllicTelemetryStore::Reset()
{
	Cols.Reset();
	Latest.Init(NaNv, Vars.Num());
	BadLines = 0;
	Offset = LastRawTs = LastEff = T0 = 0.0;
	bHaveLast = bHaveT0 = false;
}

bool FEllicTelemetryStore::FeedLine(const FString& InLine)
{
	const FString Line = InLine.TrimStartAndEnd();
	if (Line.IsEmpty()) return false;

	TArray<FString> F;
	Line.ParseIntoArray(F, TEXT(","), false);

	double Ts = 0.0;
	if (F.Num() < 2 || !ToNum(F[1], Ts)) { ++BadLines; return false; }

	const FString& Type = F[0];
	TArray<TPair<FName, double>> Out;
	auto Put = [&Out](const FString& Id, double V) { Out.Emplace(FName(*Id), V); };
	bool bOk = true;

	if (Type == TEXT("M"))
	{
		// M,ts,raw,cont,delta,valDelta,mode,flags,leftWheelDelta,rightWheelDelta[,fire,fire_count]
		if (F.Num() != 10 && F.Num() != 12) bOk = false;
		else
		{
			const int32 ValueCount = F.Num() - 2;
			double N[10] = {};
			for (int32 i = 0; i < ValueCount; ++i)
			{
				if (!ToNum(F[2 + i], N[i])) { bOk = false; break; }
			}
			if (bOk)
			{
				Put(TEXT("raw"), N[0]); Put(TEXT("cont"), N[1]);
				Put(TEXT("delta"), N[2]); Put(TEXT("valDelta"), N[3]);
				Put(TEXT("mode"), N[4]);
				const int32 Fl = static_cast<int32>(N[5]);
				Put(TEXT("brakeL"), (Fl & 1) ? 1 : 0);
				Put(TEXT("brakeR"), (Fl & 2) ? 1 : 0);
				Put(TEXT("turn"),   (Fl & 4) ? 1 : 0);
				Put(TEXT("lwd"), N[6]); Put(TEXT("rwd"), N[7]);
				if (F.Num() == 12)
				{
					Put(TEXT("fire"), N[8] != 0.0 ? 1 : 0);
					Put(TEXT("fireCount"), N[9]);
				}
			}
		}
	}
	else if (Type == TEXT("L") || Type == TEXT("R"))
	{
		// L,ts,online,state,traj,iq,vel,vbus,ibus,axisErr,motorErr,encErr,ctrlErr,tx,rx
		if (F.Num() != 15) bOk = false;
		else
		{
			double Nm[15] = {};
			const int32 NumIdx[] = { 2, 3, 4, 5, 6, 7, 8, 13, 14 };
			for (int32 i : NumIdx) if (!ToNum(F[i], Nm[i])) bOk = false;
			for (int32 i = 9; i <= 12; ++i) if (!ToHex(F[i], Nm[i])) bOk = false;
			if (bOk)
			{
				const FString S = Type;
				Put(S + TEXT("_online"), Nm[2]);
				Put(S + TEXT("_state"), Nm[3]);
				Put(S + TEXT("_traj"), Nm[4]);
				Put(S + TEXT("_iq"), Nm[5]);
				Put(S + TEXT("_vel"), Nm[6]);
				Put(S + TEXT("_vbus"), Nm[7]);
				Put(S + TEXT("_ibus"), Nm[8]);
				Put(S + TEXT("_axisErr"), Nm[9]);
				Put(S + TEXT("_motorErr"), Nm[10]);
				Put(S + TEXT("_encErr"), Nm[11]);
				Put(S + TEXT("_ctrlErr"), Nm[12]);
				Put(S + TEXT("_tx"), Nm[13]);
				Put(S + TEXT("_rx"), Nm[14]);
			}
		}
	}
	else if (Type == TEXT("E"))
	{
		// E,ts + 15 счётчиков (v3) или + 17 счётчиков (v3.3).
		const int32 ValueCount = F.Num() - 2;
		if (ValueCount != 15 && ValueCount != 17) bOk = false;
		else
		{
			for (int32 i = 0; i < ValueCount; ++i)
			{
				double V = 0.0;
				if (!ToNum(F[2 + i], V)) { bOk = false; break; }
				Put(EIds[i], V);
			}
		}
	}
	else if (Type == TEXT("D"))
	{
		// 17 значений (до v3.2), 19 (v3.2) или 20 (v3.3).
		const int32 ValueCount = F.Num() - 2;
		if (ValueCount != 17 && ValueCount != 19 && ValueCount != 20) bOk = false;
		else
		{
			for (int32 i = 0; i < ValueCount; ++i)
			{
				double V = 0.0;
				if (!ToNum(F[2 + i], V)) { bOk = false; break; }
				Put(DIds[i], V);
			}
		}
	}
	else if (Type == TEXT("C"))
	{
		if (F.Num() != 16) bOk = false;
		else
		{
			for (int32 i = 0; i < 14; ++i)
			{
				double V = 0.0;
				if (!ToNum(F[2 + i], V)) { bOk = false; break; }
				Put(CIds[i], V);
			}
		}
	}
	else
	{
		bOk = false;
	}

	if (!bOk) { ++BadLines; return false; }

	// Перезагрузка ESP32: ts пошёл назад, продолжаем ось времени без разрыва
	if (bHaveLast && Ts < LastRawTs)
	{
		Offset = LastEff + PeriodMs - Ts;
	}
	LastRawTs = Ts;
	bHaveLast = true;
	const double Eff = Ts + Offset;
	LastEff = Eff;
	if (!bHaveT0) { T0 = Eff; bHaveT0 = true; }

	if (Cols.Num() == 0 || Cols.Last().EffTs != Eff)
	{
		FEllicColumn C;
		C.EffTs = Eff;
		C.T = (Eff - T0) / 1000.0;
		C.V.Init(NaNv, Vars.Num());
		Cols.Add(MoveTemp(C));
		if (Cols.Num() > MaxColumns) Cols.RemoveAt(0, 5000);
	}

	FEllicColumn& Col = Cols.Last();
	for (const TPair<FName, double>& P : Out)
	{
		const int32 Idx = IndexOf(P.Key);
		if (Idx != INDEX_NONE)
		{
			Col.V[Idx] = P.Value;
			Latest[Idx] = P.Value;
		}
	}
	return true;
}
