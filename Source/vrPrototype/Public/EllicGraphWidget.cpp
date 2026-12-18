#include "EllicGraphWidget.h"
#include "EllicTelemetryActor.h"
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Kismet/GameplayStatics.h"
#include "Rendering/DrawElements.h"
#include "Rendering/SlateRenderer.h"
#include "Styling/CoreStyle.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Widgets/SWidget.h"

// Написано под UE 5.x (ToPaintGeometry(size, FSlateLayoutTransform))

namespace
{
	constexpr float LEFT = 170.f;    // ширина колонки с названиями
	constexpr float RIGHT = 96.f;    // ширина колонки со значениями
	constexpr float AXIS_H = 26.f;
	constexpr float H_GROUP = 24.f, H_LINE = 54.f, H_LANE = 26.f;

	// Палитра из HTML
	const FLinearColor CBg(FColor(0x14, 0x16, 0x0f));
	const FLinearColor CBand(FColor(0x1b, 0x1e, 0x15));
	const FLinearColor CBorder(FColor(0x33, 0x37, 0x2a));
	const FLinearColor CText(FColor(0xe9, 0xe4, 0xd3));
	const FLinearColor CMuted(FColor(0x8d, 0x92, 0x80));
	const FLinearColor CAmber(FColor(0xe3, 0xa8, 0x57));
	const FLinearColor CTeal(FColor(0x6f, 0xa8, 0x9c));
	const FLinearColor CRed(FColor(0xc9, 0x6a, 0x4f));
	const FLinearColor SeriesColors[] = {
		FLinearColor(FColor(0xe3, 0xa8, 0x57)), FLinearColor(FColor(0x6f, 0xa8, 0x9c)),
		FLinearColor(FColor(0xc9, 0x6a, 0x4f)), FLinearColor(FColor(0x9a, 0xa6, 0xd8)),
		FLinearColor(FColor(0xc9, 0xc0, 0x5a)), FLinearColor(FColor(0xb9, 0x87, 0xc9)),
		FLinearColor(FColor(0x7e, 0xc9, 0x6a)) };

	FLinearColor WithAlpha(FLinearColor C, float A) { C.A = A; return C; }

	struct FView
	{
		const FEllicTelemetryStore* S = nullptr;
		double t0 = 0, t1 = 1, span = 1;
		float W = 0, plotL = 0, plotR = 0, plotW = 0;
		int32 i0 = 0, i1 = -1;
		bool bDense = false;
		int32 hoverIdx = -1;
		FSlateFontInfo F9, F10, F10B, F11B, F12B;
	};

	float XOf(const FView& V, double t)
	{
		return FMath::Clamp(V.plotL + static_cast<float>((t - V.t0) / V.span) * V.plotW, V.plotL, V.plotR);
	}

	bool Has(double x) { return !FMath::IsNaN(x); }

	// ---- примитивы (исправлен конфликт имен с помощью DrawRect)
	void DrawRect(FPaintContext& C, float x, float y, float w, float h, const FLinearColor& Col)
	{
		if (w <= 0.f || h <= 0.f) return;
		FSlateDrawElement::MakeBox(C.OutDrawElements, ++C.MaxLayer,
			C.AllottedGeometry.ToPaintGeometry(FVector2D(w, h), FSlateLayoutTransform(FVector2D(x, y))),
			FCoreStyle::Get().GetBrush("GenericWhiteBox"), ESlateDrawEffect::None, Col);
	}

	void Line(FPaintContext& C, float x0, float y0, float x1, float y1, const FLinearColor& Col, float Th = 1.f)
	{
		UWidgetBlueprintLibrary::DrawLine(C, FVector2D(x0, y0), FVector2D(x1, y1), Col, false, Th);
	}

	void Poly(FPaintContext& C, const TArray<FVector2D>& P, const FLinearColor& Col, float Th)
	{
		if (P.Num() >= 2) UWidgetBlueprintLibrary::DrawLines(C, P, Col, true, Th);
	}

	// Align: 0 слева, 1 справа, 2 по центру. y = вертикальный центр текста
	void Txt(FPaintContext& C, const FString& S, float x, float yc, const FSlateFontInfo& Font,
		const FLinearColor& Col, int32 Align = 0)
	{
		if (S.IsEmpty() || !FSlateApplication::IsInitialized()) return;
		const FVector2D Sz = FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(S, Font);
		float px = x;
		if (Align == 1) px = x - Sz.X; else if (Align == 2) px = x - Sz.X * 0.5f;
		FSlateDrawElement::MakeText(C.OutDrawElements, ++C.MaxLayer,
			C.AllottedGeometry.ToPaintGeometry(Sz, FSlateLayoutTransform(FVector2D(px, yc - Sz.Y * 0.5f))),
			S, Font, ESlateDrawEffect::None, Col);
	}

	// ---- форматирование
	FString FmtVal(const FEllicVarDef& D, double v)
	{
		if (!Has(v)) return TEXT("-");
		if (D.bHex) return FString::Printf(TEXT("%llX"), static_cast<uint64>(v));
		if (D.bInt || D.Kind != EEllicKind::Num) return FString::Printf(TEXT("%d"), FMath::RoundToInt(v));
		const double a = FMath::Abs(v);
		if (a >= 1000) return FString::Printf(TEXT("%.0f"), v);
		if (a >= 100) return FString::Printf(TEXT("%.1f"), v);
		return FString::Printf(TEXT("%.2f"), v);
	}

	FString FmtScale(double v)
	{
		const double a = FMath::Abs(v);
		if (a >= 100) return FString::Printf(TEXT("%.0f"), v);
		if (a >= 10) return FString::Printf(TEXT("%.1f"), v);
		return FString::Printf(TEXT("%.2f"), v);
	}

	double NiceStep(double range, float plotW)
	{
		const double raw = range / FMath::Max(1.f, plotW / 90.f);
		static const double Steps[] = { 0.2, 0.5, 1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 900, 1800, 3600, 7200 };
		for (double s : Steps) if (s >= raw) return s;
		return 7200.0;
	}

	FString FmtT(double t, double step)
	{
		if (t >= 120 || step >= 60)
		{
			const int32 m = FMath::FloorToInt(t / 60.0), s = FMath::RoundToInt(FMath::Fmod(t, 60.0));
			return FString::Printf(TEXT("%d:%02d"), m, s);
		}
		return step < 1 ? FString::Printf(TEXT("%.1f"), t) : FString::Printf(TEXT("%g"), FMath::RoundToDouble(t * 10) / 10);
	}

	double ValueAt(const FView& V, int32 Idx)
	{
		if (Idx == INDEX_NONE) return (double)NAN;
		return V.hoverIdx >= 0 ? V.S->Cols[V.hoverIdx].V[Idx] : V.S->Latest[Idx];
	}

	FLinearColor DotColor(const FEllicVarDef& D, double x)
	{
		const bool bZero = (x == 0.0);
		if (D.Kind == EEllicKind::Err) return bZero ? CMuted : CRed;
		if (D.Kind == EEllicKind::Ok) return bZero ? CRed : CTeal;
		return bZero ? CMuted : CAmber;
	}

	float LevelOf(const FEllicVarDef& D, double x)
	{
		if (D.Kind == EEllicKind::Enum) return FMath::Clamp(static_cast<float>(x / D.Max), 0.f, 1.f);
		return x == 0.0 ? 0.f : 1.f;
	}

	// ---- отрисовка строки
	void PaintRow(FPaintContext& C, const FView& V, const FEllicRowDef& R, float y0)
	{
		const FEllicTelemetryStore& S = *V.S;
		const TArray<FEllicColumn>& Cols = S.Cols;
		const float W = V.W, h = R.H;

		if (R.Type == EEllicRowType::Group)
		{
			DrawRect(C, 0, y0, W, h, CBand);
			Txt(C, R.Title.ToUpper(), 8, y0 + h * 0.5f, V.F12B, CAmber);
			return;
		}

		Line(C, 0, y0 + h - 0.5f, W, y0 + h - 0.5f, CBorder);

		if (R.Type == EEllicRowType::Line)
		{
			const FEllicVarDef& D = S.Vars[R.Var];
			Txt(C, D.Name, 16, y0 + 14, V.F10, CText);
			Txt(C, FmtVal(D, ValueAt(V, R.Var)), V.plotR + 8, y0 + h * 0.5f, V.F12B, CAmber);

			double mn = TNumericLimits<double>::Max(), mx = -TNumericLimits<double>::Max();
			for (int32 i = V.i0; i <= V.i1; ++i)
			{
				const double x = Cols[i].V[R.Var];
				if (Has(x)) { mn = FMath::Min(mn, x); mx = FMath::Max(mx, x); }
			}
			if (mn > mx) return;
			if (mn == mx) { const double d = FMath::Abs(mn) * 0.05; mn -= d ? d : 1.0; mx += d ? d : 1.0; }
			const double pad = (mx - mn) * 0.08; mn -= pad; mx += pad;

			const float top = y0 + 6, bot = y0 + h - 6;
			auto YOf = [&](double x) { return bot - static_cast<float>((x - mn) / (mx - mn)) * (bot - top); };

			Txt(C, FmtScale(mx), V.plotL - 6, top + 5, V.F9, CMuted, 1);
			Txt(C, FmtScale(mn), V.plotL - 6, bot - 4, V.F9, CMuted, 1);
			if (mn < 0 && mx > 0) Line(C, V.plotL, YOf(0), V.plotR, YOf(0), CBorder);

			TArray<FVector2D> P;
			if (!V.bDense)
			{
				double prevT = 0; bool bHave = false;
				for (int32 i = V.i0; i <= V.i1; ++i)
				{
					const double x = Cols[i].V[R.Var];
					if (!Has(x)) continue;
					const double t = Cols[i].T;
					if (bHave && t - prevT > 1.0) { Poly(C, P, CAmber, 1.4f); P.Reset(); }
					P.Add(FVector2D(XOf(V, t), YOf(x)));
					prevT = t; bHave = true;
				}
				Poly(C, P, CAmber, 1.4f);
			}
			else
			{
				int32 curPx = INT_MIN; double lo = 0, hi = 0;
				auto Flush = [&]()
				{
					if (curPx == INT_MIN) return;
					P.Add(FVector2D(curPx + 0.5f, YOf(lo)));
					P.Add(FVector2D(curPx + 0.5f, YOf(hi)));
				};
				for (int32 i = V.i0; i <= V.i1; ++i)
				{
					const double x = Cols[i].V[R.Var];
					if (!Has(x)) continue;
					const int32 px = FMath::FloorToInt(XOf(V, Cols[i].T));
					if (px != curPx) { Flush(); curPx = px; lo = hi = x; }
					else { lo = FMath::Min(lo, x); hi = FMath::Max(hi, x); }
				}
				Flush();
				Poly(C, P, CAmber, 1.2f);
			}
		}
		else if (R.Type == EEllicRowType::Lane)
		{
			const FEllicVarDef& D = S.Vars[R.Var];
			Txt(C, D.Name, 16, y0 + h * 0.5f, V.F10, CText);
			const double val = ValueAt(V, R.Var);
			Txt(C, FmtVal(D, val), V.plotR + 8, y0 + h * 0.5f, V.F12B, Has(val) ? DotColor(D, val) : CMuted);

			auto YL = [&](float lv) { return y0 + h - 6 - lv * (h - 14); };
			struct FChange { float px, py; double x; };
			TArray<FChange> Changes;
			TArray<FVector2D> P;
			double prevT = 0, prevVal = 0; float prevY = 0; bool bHave = false;

			for (int32 i = V.i0; i <= V.i1; ++i)
			{
				const double x = Cols[i].V[R.Var];
				if (!Has(x)) continue;
				const double t = Cols[i].T;
				const float px = XOf(V, t), py = YL(LevelOf(D, x));
				if (bHave && t - prevT > 1.0) { Poly(C, P, WithAlpha(CMuted, 0.6f), 1.f); P.Reset(); bHave = false; }
				if (!bHave) P.Add(FVector2D(px, py));
				else { P.Add(FVector2D(px, prevY)); P.Add(FVector2D(px, py)); }
				if (!bHave || x != prevVal) Changes.Add({ px, py, x });
				prevT = t; prevY = py; prevVal = x; bHave = true;
			}
			Poly(C, P, WithAlpha(CMuted, 0.6f), 1.f);

			float lastLabelX = -1e9f;
			for (const FChange& Ch : Changes)
			{
				DrawRect(C, Ch.px - 2.5f, Ch.py - 2.5f, 5, 5, DotColor(D, Ch.x));
				if (Ch.px - lastLabelX >= 30.f)
				{
					Txt(C, FmtVal(D, Ch.x), Ch.px + 6, Ch.py < y0 + h * 0.5f ? Ch.py + 7 : Ch.py - 7, V.F9, CText);
					lastLabelX = Ch.px;
				}
			}
		}
		else if (R.Type == EEllicRowType::Errs)
		{
			const FEllicErrChart& Ch = S.ErrCharts[R.Chart];
			Txt(C, Ch.Title, 16, y0 + 11, V.F11B, CText);

			TArray<int32> Idx;
			for (const FName& Id : Ch.Ids) Idx.Add(S.IndexOf(Id));

			double mx = 1;
			for (int32 i = V.i0; i <= V.i1; ++i)
				for (int32 ix : Idx) if (ix != INDEX_NONE) { const double x = Cols[i].V[ix]; if (Has(x) && x > mx) mx = x; }

			const float top = y0 + 8, bot = y0 + h - 8;
			auto YOf = [&](double x) { return bot - static_cast<float>(x / mx) * (bot - top); };
			Txt(C, FString::Printf(TEXT("%d"), FMath::RoundToInt(mx)), V.plotL - 6, top + 4, V.F9, CMuted, 1);
			Txt(C, TEXT("0"), V.plotL - 6, bot, V.F9, CMuted, 1);
			Line(C, V.plotL, bot + 0.5f, V.plotR, bot + 0.5f, CBorder);

			for (int32 k = 0; k < Idx.Num(); ++k)
			{
				const FLinearColor Col = SeriesColors[k % UE_ARRAY_COUNT(SeriesColors)];
				const float ly = y0 + 26 + k * 14;
				DrawRect(C, 16, ly - 4, 8, 8, Col);
				Txt(C, Ch.Names[k], 30, ly, V.F9, CText);
				const double val = ValueAt(V, Idx[k]);
				Txt(C, Has(val) ? FString::Printf(TEXT("%d"), FMath::RoundToInt(val)) : TEXT("-"),
					V.plotR + 8, ly, V.F11B, (Has(val) && val > 0) ? Col : CMuted);

				if (Idx[k] == INDEX_NONE) continue;
				TMap<int32, double> Buckets;
				for (int32 i = V.i0; i <= V.i1; ++i)
				{
					const double x = Cols[i].V[Idx[k]];
					if (!Has(x) || x <= 0) continue;
					const int32 px = FMath::FloorToInt(XOf(V, Cols[i].T));
					double& Cur = Buckets.FindOrAdd(px, 0.0);
					if (x > Cur) Cur = x;
				}
				for (const TPair<int32, double>& B : Buckets)
				{
					Line(C, B.Key + 0.5f, bot, B.Key + 0.5f, YOf(B.Value), Col, 1.4f);
					DrawRect(C, B.Key - 2.5f, YOf(B.Value) - 3.f, 6, 6, Col);
				}
			}
		}
	}
}

// ======================= Виджет =======================

void UEllicGraphWidget::NativeConstruct()
{
	Super::NativeConstruct();
	BuildRows();
}

void UEllicGraphWidget::BuildRows()
{
	Rows.Reset();
	const FEllicTelemetryStore Defs;
	static const TCHAR* GroupTitles[] = {
		TEXT("Shaft and motion"),
		TEXT("Left wheel"),
		TEXT("Right wheel"),
		TEXT(""),
		TEXT("System and CAN (D)"),
		TEXT("CAN frames (C)")
	};

	auto Add = [this](EEllicRowType T, int32 Var, int32 Chart, const FString& Title, float H)
	{
		FEllicRowDef R; R.Type = T; R.Var = Var; R.Chart = Chart; R.Title = Title; R.H = H;
		Rows.Add(R);
	};

	for (int32 g = 0; g < 6; ++g)
	{
		if (g == 3)
		{
			continue; // errors are rendered as charts below
		}
		Add(EEllicRowType::Group, INDEX_NONE, INDEX_NONE, GroupTitles[g], H_GROUP);
		for (int32 i = 0; i < Defs.Vars.Num(); ++i)
			if (Defs.Vars[i].Group == g && Defs.Vars[i].Kind == EEllicKind::Num)
				Add(EEllicRowType::Line, i, INDEX_NONE, FString(), H_LINE);
		for (int32 i = 0; i < Defs.Vars.Num(); ++i)
			if (Defs.Vars[i].Group == g && Defs.Vars[i].Kind != EEllicKind::Num)
				Add(EEllicRowType::Lane, i, INDEX_NONE, FString(), H_LANE);
	}
	Add(EEllicRowType::Group, INDEX_NONE, INDEX_NONE, TEXT("Errors - events per packet"), H_GROUP);
	for (int32 c = 0; c < Defs.ErrCharts.Num(); ++c)
		Add(EEllicRowType::Errs, INDEX_NONE, c, FString(), FMath::Max(72.f, 24.f + Defs.ErrCharts[c].Ids.Num() * 14.f));

	float y = 0.f;
	for (FEllicRowDef& R : Rows) { R.Y = y; y += R.H; }
	TotalH = y + 8.f;
}

void UEllicGraphWidget::NativeTick(const FGeometry& MyGeometry, float InDeltaTime)
{
	Super::NativeTick(MyGeometry, InDeltaTime);
	ViewH = MyGeometry.GetLocalSize().Y;

	FindTimer += InDeltaTime;
	if (!TelemetryActor && FindTimer > 1.f)
	{
		FindTimer = 0.f;
		TelemetryActor = Cast<AEllicTelemetryActor>(
			UGameplayStatics::GetActorOfClass(this, AEllicTelemetryActor::StaticClass()));
	}

	TakeWidget()->Invalidate(EInvalidateWidgetReason::Paint);
}

void UEllicGraphWidget::SetPaused(bool bInPaused)
{
	bPaused = bInPaused;
	if (bPaused && TelemetryActor)
	{
		const TArray<FEllicColumn>& Cols = TelemetryActor->GetStore().Cols;
		PausedEnd = Cols.Num() ? Cols.Last().T : 0.0;
	}
}

void UEllicGraphWidget::ClearData()
{
	if (TelemetryActor) TelemetryActor->ResetTelemetry();
	bPaused = false;
	ScrollY = 0.f;
}

FReply UEllicGraphWidget::NativeOnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	HoverX = InGeometry.AbsoluteToLocal(InMouseEvent.GetScreenSpacePosition()).X;
	return FReply::Unhandled();
}

void UEllicGraphWidget::NativeOnMouseLeave(const FPointerEvent& InMouseEvent)
{
	HoverX = -1.f;
	Super::NativeOnMouseLeave(InMouseEvent);
}

FReply UEllicGraphWidget::NativeOnMouseWheel(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent)
{
	const float MaxScroll = FMath::Max(0.f, TotalH - (ViewH - AXIS_H));
	ScrollY = FMath::Clamp(ScrollY - InMouseEvent.GetWheelDelta() * 60.f, 0.f, MaxScroll);
	return FReply::Handled();
}

int32 UEllicGraphWidget::NativePaint(const FPaintArgs& Args, const FGeometry& Geo,
	const FSlateRect& Cull, FSlateWindowElementList& Out, int32 LayerId,
	const FWidgetStyle& Style, bool bParentEnabled) const
{
	LayerId = Super::NativePaint(Args, Geo, Cull, Out, LayerId, Style, bParentEnabled);
	if (!TelemetryActor || Rows.Num() == 0) return LayerId;

	FPaintContext C(Geo, Cull, Out, LayerId, Style, bParentEnabled);
	const FEllicTelemetryStore& S = TelemetryActor->GetStore();
	const TArray<FEllicColumn>& Cols = S.Cols;
	const FVector2D Size = Geo.GetLocalSize();

	FView V;
	V.S = &S;
	V.W = Size.X;
	V.plotL = LEFT; V.plotR = Size.X - RIGHT; V.plotW = V.plotR - V.plotL;
	if (V.plotW < 50.f) return LayerId;
	V.F9 = FCoreStyle::GetDefaultFontStyle("Regular", 9);
	V.F10 = FCoreStyle::GetDefaultFontStyle("Regular", 10);
	V.F10B = FCoreStyle::GetDefaultFontStyle("Bold", 10);
	V.F11B = FCoreStyle::GetDefaultFontStyle("Bold", 11);
	V.F12B = FCoreStyle::GetDefaultFontStyle("Bold", 12);

	const int32 n = Cols.Num();
	const double lastT = n ? Cols.Last().T : 0.0;
	double end = bPaused ? PausedEnd : lastT, start;
	if (WindowSeconds > 0.f)
	{
		if (end < WindowSeconds) { start = 0; end = WindowSeconds; } else start = end - WindowSeconds;
	}
	else { start = 0; end = FMath::Max(end, 10.0); }
	V.t0 = start; V.t1 = end; V.span = end - start;

	auto LowerBound = [&](double t)
	{
		int32 lo = 0, hi = n;
		while (lo < hi) { const int32 m = (lo + hi) >> 1; if (Cols[m].T < t) lo = m + 1; else hi = m; }
		return lo;
	};
	V.i0 = FMath::Max(0, LowerBound(V.t0) - 1);
	V.i1 = FMath::Min(n - 1, LowerBound(V.t1) + 1);
	if (V.i1 < V.i0) V.i1 = V.i0 - 1;
	V.bDense = (V.i1 - V.i0) > V.plotW * 1.5f;

	if (n > 0 && HoverX >= V.plotL && HoverX <= V.plotR)
	{
		const double ht = V.t0 + (HoverX - V.plotL) / V.plotW * V.span;
		int32 k = FMath::Min(LowerBound(ht), n - 1);
		if (k > 0 && FMath::Abs(Cols[k - 1].T - ht) < FMath::Abs(Cols[k].T - ht)) --k;
		V.hoverIdx = k;
	}

	DrawRect(C, 0, 0, Size.X, Size.Y, CBg);
	const double step = NiceStep(V.span, V.plotW);
	TArray<double> Ticks;
	for (double t = FMath::CeilToDouble(V.t0 / step) * step; t <= V.t1 + 1e-9; t += step) Ticks.Add(t);
	for (double t : Ticks)
	{
		const float x = FMath::RoundToFloat(XOf(V, t)) + 0.5f;
		Line(C, x, AXIS_H, x, Size.Y, WithAlpha(CBorder, 0.45f));
	}

	for (const FEllicRowDef& R : Rows)
	{
		const float y0 = AXIS_H + R.Y - ScrollY;
		if (y0 + R.H < AXIS_H || y0 > Size.Y) continue;
		PaintRow(C, V, R, y0);
	}

	if (V.hoverIdx >= 0)
	{
		const float x = FMath::RoundToFloat(XOf(V, Cols[V.hoverIdx].T)) + 0.5f;
		Line(C, x, AXIS_H, x, Size.Y, WithAlpha(CAmber, 0.7f));
	}
	Line(C, V.plotL + 0.5f, AXIS_H, V.plotL + 0.5f, Size.Y, CBorder);
	Line(C, V.plotR + 0.5f, AXIS_H, V.plotR + 0.5f, Size.Y, CBorder);

	DrawRect(C, 0, 0, Size.X, AXIS_H, CBg);
	Line(C, 0, AXIS_H - 0.5f, Size.X, AXIS_H - 0.5f, CBorder);
	for (double t : Ticks) Txt(C, FmtT(t, step), XOf(V, t), AXIS_H * 0.5f, V.F9, CMuted, 2);
	Txt(C, FString::Printf(TEXT("s | pk %d | bad %d"), n, S.BadLines), 8, AXIS_H * 0.5f, V.F9, CMuted);
	if (V.hoverIdx >= 0)
	{
		const float tx = XOf(V, Cols[V.hoverIdx].T);
		DrawRect(C, tx - 28, 2, 56, AXIS_H - 6, CAmber);
		Txt(C, FString::Printf(TEXT("%.1f s"), Cols[V.hoverIdx].T), tx, AXIS_H * 0.5f - 1, V.F9, CBg, 2);
	}

	return C.MaxLayer + 1;
}