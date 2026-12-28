#include "EllicBossWidgets.h"

#include "EllicBossVisuals.h"
#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/ProgressBar.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"

namespace
{
	UTextBlock* MakeBossText(UWidgetTree* Tree, const FString& Str, int32 Size, const FLinearColor& Color, bool bBold = false)
	{
		UTextBlock* T = Tree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass());
		T->SetText(FText::FromString(Str));
		FSlateFontInfo Font = T->GetFont();
		Font.Size = Size;
		if (bBold)
		{
			Font.TypefaceFontName = FName(TEXT("Bold"));
		}
		T->SetFont(Font);
		T->SetColorAndOpacity(FSlateColor(Color));
		T->SetAutoWrapText(false);
		return T;
	}

	UProgressBar* MakeBossBar(UWidgetTree* Tree, const FLinearColor& Fill, float Height = 0.0f)
	{
		UProgressBar* Bar = Tree->ConstructWidget<UProgressBar>(UProgressBar::StaticClass());
		Bar->SetPercent(1.0f);
		Bar->SetFillColorAndOpacity(Fill);
		Bar->SetBarFillType(EProgressBarFillType::LeftToRight);
		Bar->SetBorderPadding(FVector2D(0.0f, 0.0f));
		return Bar;
	}
}

// ---------------------------------------------------------------------------
// UEllicHunterBarWidget
// ---------------------------------------------------------------------------
void UEllicHunterBarWidget::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	if (!WidgetTree || WidgetTree->RootWidget)
	{
		return;
	}
	UCanvasPanel* Root = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("Root"));
	WidgetTree->RootWidget = Root;

	// Панель заполняет весь DrawSize (640x220), чтобы полоска была крупной и читалась издалека.
	UBorder* Panel = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("Panel"));
	Panel->SetBrushColor(FLinearColor(0.015f, 0.028f, 0.06f, 0.92f));
	Panel->SetPadding(FMargin(16.0f, 8.0f, 16.0f, 8.0f));
	if (UCanvasPanelSlot* CanvasSlot = Root->AddChildToCanvas(Panel))
	{
		CanvasSlot->SetAnchors(FAnchors(0.0f, 0.0f, 1.0f, 1.0f));
		CanvasSlot->SetOffsets(FMargin(0.0f));
	}

	UVerticalBox* Box = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
	Panel->SetContent(Box);

	NameText = MakeBossText(WidgetTree, TEXT("Охотник"), 34, FLinearColor(1.0f, 0.94f, 0.82f, 1.0f), true);
	NameText->SetJustification(ETextJustify::Center);
	if (UVerticalBoxSlot* S = Box->AddChildToVerticalBox(NameText))
	{
		S->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 4.0f));
		S->SetHorizontalAlignment(HAlign_Fill);
	}

	// Толстая полоса HP занимает всё свободное место панели.
	HpBar = MakeBossBar(WidgetTree, FLinearColor(0.15f, 0.85f, 0.35f, 1.0f));
	HpBar->SetFillColorAndOpacity(FLinearColor(0.15f, 0.85f, 0.35f, 1.0f));
	HpBar->SetPercent(1.0f);
	if (UVerticalBoxSlot* S = Box->AddChildToVerticalBox(HpBar))
	{
		S->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 4.0f));
		S->SetHorizontalAlignment(HAlign_Fill);
		S->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	}

	StatusText = MakeBossText(WidgetTree, TEXT("HP 2/2"), 26, FLinearColor(0.78f, 0.88f, 1.0f, 1.0f), true);
	StatusText->SetJustification(ETextJustify::Center);
	if (UVerticalBoxSlot* S = Box->AddChildToVerticalBox(StatusText))
	{
		S->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 0.0f));
		S->SetHorizontalAlignment(HAlign_Fill);
	}
}

void UEllicHunterBarWidget::SetHunterData(const FString& InName, int32 InHp, int32 InMaxHp, bool bInAlive, float InRespawnIn, float InProtectIn)
{
	if (NameText)
	{
		NameText->SetText(FText::FromString(InName.IsEmpty() ? TEXT("Охотник") : InName));
	}
	const float Pct = (bInAlive && InMaxHp > 0) ? FMath::Clamp(static_cast<float>(InHp) / static_cast<float>(InMaxHp), 0.0f, 1.0f) : 0.0f;
	if (HpBar)
	{
		HpBar->SetPercent(Pct);
		const FLinearColor BarColor = !bInAlive ? FLinearColor(0.35f, 0.38f, 0.45f, 1.0f)
			: (InProtectIn > 0.0f ? FLinearColor(0.2f, 0.75f, 0.98f, 1.0f)
				: (InHp > 1 ? FLinearColor(0.15f, 0.85f, 0.35f, 1.0f) : FLinearColor(0.95f, 0.25f, 0.2f, 1.0f)));
		HpBar->SetFillColorAndOpacity(BarColor);
	}
	if (StatusText)
	{
		FString Status;
		FLinearColor Col(0.78f, 0.88f, 1.0f, 1.0f);
		if (!bInAlive)
		{
			Status = FString::Printf(TEXT("Возрождение %.1f с"), FMath::Max(0.0f, InRespawnIn));
			Col = FLinearColor(1.0f, 0.68f, 0.3f, 1.0f);
		}
		else if (InProtectIn > 0.0f)
		{
			Status = FString::Printf(TEXT("Щит %.1f с · HP %d/%d"), InProtectIn, InHp, InMaxHp);
			Col = FLinearColor(0.35f, 0.82f, 1.0f, 1.0f);
		}
		else
		{
			Status = FString::Printf(TEXT("HP %d/%d"), InHp, InMaxHp);
		}
		StatusText->SetText(FText::FromString(Status));
		StatusText->SetColorAndOpacity(FSlateColor(Col));
	}
}

// ---------------------------------------------------------------------------
// UEllicBossCabinWidget
// ---------------------------------------------------------------------------
void UEllicBossCabinWidget::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	if (!WidgetTree || WidgetTree->RootWidget)
	{
		return;
	}
	UCanvasPanel* Root = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("Root"));
	WidgetTree->RootWidget = Root;

	UBorder* Panel = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("BossPanel"));
	Panel->SetBrushColor(FLinearColor(0.012f, 0.025f, 0.055f, 0.94f));
	Panel->SetPadding(FMargin(14.0f, 10.0f, 14.0f, 10.0f));
	if (UCanvasPanelSlot* CanvasSlot = Root->AddChildToCanvas(Panel))
	{
		CanvasSlot->SetAnchors(FAnchors(0.0f, 0.0f, 1.0f, 1.0f));
		CanvasSlot->SetOffsets(FMargin(0.0f));
	}

	UVerticalBox* MainBox = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
	Panel->SetContent(MainBox);

	UHorizontalBox* HeaderRow = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass());
	if (UVerticalBoxSlot* S = MainBox->AddChildToVerticalBox(HeaderRow))
	{
		S->SetHorizontalAlignment(HAlign_Fill);
		S->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 2.0f));
	}
	TitleText = MakeBossText(WidgetTree, TEXT("ELLIC // КАБИНА ПИЛОТА"), 22, FLinearColor(0.45f, 0.85f, 1.0f, 1.0f), true);
	if (UHorizontalBoxSlot* S = HeaderRow->AddChildToHorizontalBox(TitleText)) { S->SetSize(FSlateChildSize(ESlateSizeRule::Fill)); }
	TimerText = MakeBossText(WidgetTree, TEXT("РАУНД 0 · 0:00"), 22, FLinearColor(1.0f, 0.84f, 0.35f, 1.0f), true);
	TimerText->SetJustification(ETextJustify::Right);
	if (UHorizontalBoxSlot* S = HeaderRow->AddChildToHorizontalBox(TimerText)) { S->SetHorizontalAlignment(HAlign_Right); }

	ObjectiveText = MakeBossText(WidgetTree, TEXT("ЦЕЛЬ: ожидание раунда"), 20, FLinearColor(1.0f, 0.9f, 0.55f, 1.0f), true);
	ObjectiveText->SetAutoWrapText(true);
	if (UVerticalBoxSlot* S = MainBox->AddChildToVerticalBox(ObjectiveText))
	{
		S->SetHorizontalAlignment(HAlign_Fill);
		S->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 6.0f));
	}

	UHorizontalBox* StatsRow = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass());
	if (UVerticalBoxSlot* S = MainBox->AddChildToVerticalBox(StatsRow))
	{
		S->SetHorizontalAlignment(HAlign_Fill);
		S->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 4.0f));
	}

	// Левая колонка: броня и корпус ELLIC полосками.
	UVerticalBox* LeftCol = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
	if (UHorizontalBoxSlot* S = StatsRow->AddChildToHorizontalBox(LeftCol))
	{
		S->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		S->SetPadding(FMargin(0.0f, 0.0f, 12.0f, 0.0f));
	}
	ArmorText = MakeBossText(WidgetTree, TEXT("БРОНЯ ELLIC  0 / 0"), 20, FLinearColor(0.55f, 0.85f, 1.0f, 1.0f), true);
	if (UVerticalBoxSlot* S = LeftCol->AddChildToVerticalBox(ArmorText)) { S->SetHorizontalAlignment(HAlign_Fill); }
	ArmorBar = MakeBossBar(WidgetTree, FLinearColor(0.1f, 0.65f, 0.98f, 1.0f));
	if (UVerticalBoxSlot* S = LeftCol->AddChildToVerticalBox(ArmorBar)) { S->SetHorizontalAlignment(HAlign_Fill); S->SetPadding(FMargin(0.0f, 1.0f, 0.0f, 8.0f)); }
	HullText = MakeBossText(WidgetTree, TEXT("КОРПУС ELLIC  0 / 0"), 20, FLinearColor(1.0f, 0.78f, 0.35f, 1.0f), true);
	if (UVerticalBoxSlot* S = LeftCol->AddChildToVerticalBox(HullText)) { S->SetHorizontalAlignment(HAlign_Fill); }
	HullBar = MakeBossBar(WidgetTree, FLinearColor(0.95f, 0.55f, 0.12f, 1.0f));
	if (UVerticalBoxSlot* S = LeftCol->AddChildToVerticalBox(HullBar)) { S->SetHorizontalAlignment(HAlign_Fill); S->SetPadding(FMargin(0.0f, 1.0f, 0.0f, 0.0f)); }

	// Правая колонка: патроны (лимит магазина) и предупреждение.
	UVerticalBox* RightCol = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass());
	if (UHorizontalBoxSlot* S = StatsRow->AddChildToHorizontalBox(RightCol))
	{
		S->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
		S->SetPadding(FMargin(12.0f, 0.0f, 0.0f, 0.0f));
	}
	AmmoText = MakeBossText(WidgetTree, TEXT("ПАТРОНЫ  0 / 0"), 22, FLinearColor(0.95f, 0.97f, 1.0f, 1.0f), true);
	if (UVerticalBoxSlot* S = RightCol->AddChildToVerticalBox(AmmoText)) { S->SetHorizontalAlignment(HAlign_Fill); }
	AmmoBar = MakeBossBar(WidgetTree, FLinearColor(1.0f, 0.84f, 0.2f, 1.0f));
	if (UVerticalBoxSlot* S = RightCol->AddChildToVerticalBox(AmmoBar)) { S->SetHorizontalAlignment(HAlign_Fill); S->SetPadding(FMargin(0.0f, 1.0f, 0.0f, 5.0f)); }
	AmmoWarnText = MakeBossText(WidgetTree, TEXT(""), 17, FLinearColor(1.0f, 0.6f, 0.25f, 1.0f), true);
	AmmoWarnText->SetAutoWrapText(true);
	if (UVerticalBoxSlot* S = RightCol->AddChildToVerticalBox(AmmoWarnText)) { S->SetHorizontalAlignment(HAlign_Fill); }

	UHorizontalBox* FooterRow = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass());
	if (UVerticalBoxSlot* S = MainBox->AddChildToVerticalBox(FooterRow))
	{
		S->SetHorizontalAlignment(HAlign_Fill);
		S->SetPadding(FMargin(0.0f, 2.0f, 0.0f, 0.0f));
	}
	StateText = MakeBossText(WidgetTree, TEXT("ELLIC: СТОИТ"), 18, FLinearColor(0.95f, 0.68f, 0.25f, 1.0f), true);
	if (UHorizontalBoxSlot* S = FooterRow->AddChildToHorizontalBox(StateText)) { S->SetSize(FSlateChildSize(ESlateSizeRule::Fill)); }
	ScoreText = MakeBossText(WidgetTree, TEXT("Урон экипаж 0 : охотники 0"), 18, FLinearColor(0.8f, 0.88f, 1.0f, 1.0f), true);
	ScoreText->SetJustification(ETextJustify::Right);
	if (UHorizontalBoxSlot* S = FooterRow->AddChildToHorizontalBox(ScoreText)) { S->SetHorizontalAlignment(HAlign_Right); }
}

void UEllicBossCabinWidget::RefreshCabin(const FBossCabinState& S)
{
	if (!S.bActive)
	{
		if (TitleText) TitleText->SetText(FText::FromString(TEXT("ELLIC // КАБИНА ПИЛОТА")));
		if (TimerText) TimerText->SetText(FText::FromString(FString::Printf(TEXT("РАУНД %d · ОЖИДАНИЕ"), S.Round)));
		if (ObjectiveText) ObjectiveText->SetText(FText::FromString(TEXT("ЦЕЛЬ: ожидание старта раунда. Оператор запускает бой на экране зала.")));
		if (ArmorText) ArmorText->SetText(FText::FromString(TEXT("БРОНЯ ELLIC  — / —")));
		if (HullText) HullText->SetText(FText::FromString(TEXT("КОРПУС ELLIC  — / —")));
		if (AmmoText) AmmoText->SetText(FText::FromString(TEXT("ПАТРОНЫ  — / —")));
		if (ArmorBar) ArmorBar->SetPercent(0.0f);
		if (HullBar) HullBar->SetPercent(0.0f);
		if (AmmoBar) AmmoBar->SetPercent(0.0f);
		if (AmmoWarnText) AmmoWarnText->SetText(FText::FromString(TEXT("")));
		if (StateText) { StateText->SetText(FText::FromString(TEXT("СОСТОЯНИЕ: ОЖИДАНИЕ"))); StateText->SetColorAndOpacity(FSlateColor(FLinearColor(0.7f, 0.8f, 0.95f, 1.0f))); }
		if (ScoreText) ScoreText->SetText(FText::FromString(TEXT("")));
		return;
	}

	const int32 TotalSec = FMath::Clamp(FMath::CeilToInt(S.TimeLeft), 0, 99 * 60 + 59);
	const bool bTimed = S.Mode == TEXT("timed");
	if (TimerText)
	{
		TimerText->SetText(FText::FromString(bTimed
			? FString::Printf(TEXT("РАУНД %d · %02d:%02d"), S.Round, TotalSec / 60, TotalSec % 60)
			: FString::Printf(TEXT("РАУНД %d · ДО ПОБЕДЫ"), S.Round)));
	}
	if (ObjectiveText)
	{
		ObjectiveText->SetText(FText::FromString(bTimed
			? TEXT("ЦЕЛЬ: больше урона охотникам, чем они ELLIC · сбитые охотники возрождаются через 10 с")
			: FString::Printf(TEXT("ЦЕЛЬ: нанести охотникам %d урона до разрушения корпуса ELLIC · возрождение охотников 10 с"), FMath::RoundToInt(S.Goal))));
	}
	if (ArmorText) ArmorText->SetText(FText::FromString(FString::Printf(TEXT("БРОНЯ ELLIC  %.0f / %.0f"), S.Armor, S.MaxArmor)));
	if (ArmorBar) ArmorBar->SetPercent(S.MaxArmor > 0.0f ? FMath::Clamp(S.Armor / S.MaxArmor, 0.0f, 1.0f) : 0.0f);
	if (HullText) HullText->SetText(FText::FromString(FString::Printf(TEXT("КОРПУС ELLIC  %.0f / %.0f"), S.Hull, S.MaxHull)));
	if (HullBar) HullBar->SetPercent(S.MaxHull > 0.0f ? FMath::Clamp(S.Hull / S.MaxHull, 0.0f, 1.0f) : 0.0f);
	if (AmmoText) AmmoText->SetText(FText::FromString(FString::Printf(TEXT("ПАТРОНЫ  %d / %d"), S.PilotMag, S.PilotMaxMag)));
	if (AmmoBar) AmmoBar->SetPercent(S.PilotMaxMag > 0 ? FMath::Clamp(static_cast<float>(S.PilotMag) / static_cast<float>(S.PilotMaxMag), 0.0f, 1.0f) : 0.0f);
	if (AmmoBar)
	{
		AmmoBar->SetFillColorAndOpacity(S.PilotMag <= 0 ? FLinearColor(0.9f, 0.2f, 0.18f, 1.0f) : FLinearColor(1.0f, 0.84f, 0.2f, 1.0f));
	}
	if (AmmoWarnText)
	{
		FString Warn;
		FLinearColor WarnCol(1.0f, 0.6f, 0.25f, 1.0f);
		if (S.bPaused)
		{
			Warn = TEXT("ПАУЗА · ожидание оператора");
			WarnCol = FLinearColor(1.0f, 0.85f, 0.35f, 1.0f);
		}
		else if (S.PilotMag <= 0)
		{
			Warn = TEXT("ПУСТО — попади по жёлтой коробке, чтобы пополнить магазин");
			WarnCol = FLinearColor(1.0f, 0.35f, 0.3f, 1.0f);
		}
		else if (!S.bMoving)
		{
			Warn = TEXT("ОГОНЬ ТОЛЬКО ПРИ ДВИЖЕНИИ ELLIC — иди/двигайся, чтобы стрелять");
			WarnCol = FLinearColor(1.0f, 0.65f, 0.25f, 1.0f);
		}
		else
		{
			Warn = TEXT("Огонь готов · ЛКМ/курок — выстрел, жёлтые коробки — патроны");
			WarnCol = FLinearColor(0.55f, 0.9f, 0.65f, 1.0f);
		}
		AmmoWarnText->SetText(FText::FromString(Warn));
		AmmoWarnText->SetColorAndOpacity(FSlateColor(WarnCol));
	}
	if (StateText)
	{
		StateText->SetText(FText::FromString(S.bPaused ? TEXT("ELLIC: ПАУЗА")
			: (S.bMoving ? TEXT("ELLIC: ЕДЕТ") : TEXT("ELLIC: СТОИТ"))));
		StateText->SetColorAndOpacity(FSlateColor(S.bPaused ? FLinearColor(1.0f, 0.85f, 0.35f, 1.0f)
			: (S.bMoving ? FLinearColor(0.35f, 0.9f, 0.6f, 1.0f) : FLinearColor(1.0f, 0.65f, 0.25f, 1.0f))));
	}
	if (ScoreText)
	{
		ScoreText->SetText(FText::FromString(bTimed
			? FString::Printf(TEXT("Урон: экипаж %.0f : охотники %.0f"), S.CrewScore, S.HunterScore)
			: FString::Printf(TEXT("Цель экипажа: %.0f / %.0f · охотники %.0f"), S.CrewScore, S.Goal, S.HunterScore)));
	}
}
