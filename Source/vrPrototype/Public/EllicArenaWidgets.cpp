#include "EllicArenaWidgets.h"
#include "EllicArenaGameState.h"
#include "EllicArenaPlayerController.h"
#include "EllicArenaTypes.h"
#include "Blueprint/WidgetTree.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Border.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/TextBlock.h"
#include "Components/Button.h"
#include "Components/SizeBox.h"
#include "GameFramework/Pawn.h"
#include "UObject/UnrealType.h"

namespace
{
	UTextBlock* MakeArenaText(UWidgetTree* Tree, const FString& Str, int32 Size, const FLinearColor& Color, bool bBold = false)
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
		T->SetJustification(ETextJustify::Center);
		T->SetAutoWrapText(true);
		return T;
	}

	int32 ReadLocalAmmo(const APawn* Pawn)
	{
		if (!Pawn)
		{
			return 0;
		}
		static const FName Names[3] = { FName(TEXT("AMMO")), FName(TEXT("Ammo")), FName(TEXT("ammo")) };
		for (const FName& N : Names)
		{
			if (FIntProperty* Prop = FindFProperty<FIntProperty>(Pawn->GetClass(), N))
			{
				return Prop->GetPropertyValue_InContainer(Pawn);
			}
		}
		return 0;
	}

	FString FormatMatchTime(float Seconds)
	{
		const int32 Total = FMath::Clamp(FMath::CeilToInt(Seconds), 0, 99 * 60 + 59);
		return FString::Printf(TEXT("%02d:%02d"), Total / 60, Total % 60);
	}
}

// ---------------------------------------------------------------------------
// UEllicArenaHudWidget
// ---------------------------------------------------------------------------

void UEllicArenaHudWidget::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	if (!WidgetTree || WidgetTree->RootWidget)
	{
		return;
	}

	UCanvasPanel* Root = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("Root"));
	WidgetTree->RootWidget = Root;

	UBorder* Panel = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("Panel"));
	Panel->SetBrushColor(FLinearColor(0.015f, 0.03f, 0.075f, 0.82f));
	Panel->SetPadding(FMargin(18.0f, 6.0f, 18.0f, 6.0f));
	Panel->SetHorizontalAlignment(HAlign_Center);
	Panel->SetVerticalAlignment(VAlign_Center);
	if (UCanvasPanelSlot* PanelSlot = Root->AddChildToCanvas(Panel))
	{
		PanelSlot->SetAnchors(FAnchors(0.0f, 0.32f, 1.0f, 1.0f));
		PanelSlot->SetOffsets(FMargin(0.0f));
		PanelSlot->SetAlignment(FVector2D(0.5f, 0.5f));
	}

	const FLinearColor Gold(1.0f, 0.82f, 0.28f, 1.0f);

	HudText = MakeArenaText(WidgetTree, TEXT("ВРЕМЯ 05:00   ПУЛИ 10\nВЫ 0   СОПЕРНИК 0"), 24, FLinearColor(0.95f, 0.96f, 1.0f, 1.0f), true);
	HudText->SetAutoWrapText(false);
	HudText->SetJustification(ETextJustify::Center);
	Panel->SetContent(HudText);

	PopupText = MakeArenaText(WidgetTree, TEXT("+2"), 30, Gold, true);
	PopupText->SetAutoWrapText(false);
	PopupText->SetVisibility(ESlateVisibility::Hidden);
	if (UCanvasPanelSlot* PopupSlot = Root->AddChildToCanvas(PopupText))
	{
		PopupSlot->SetAnchors(FAnchors(0.0f, 0.0f, 1.0f, 0.32f));
		PopupSlot->SetOffsets(FMargin(0.0f));
		PopupSlot->SetAlignment(FVector2D(0.5f, 0.5f));
	}
}

void UEllicArenaHudWidget::Refresh(AEllicArenaPlayerController* PC, AEllicArenaGameState* GS, float DeltaSeconds)
{
	if (!GS)
	{
		return;
	}

	const int32 Ammo = ReadLocalAmmo(PC ? PC->GetPawn() : nullptr);
	const int32 MySlot = PC ? PC->GetArenaSlot() : -1;
	const int32 Other = MySlot == 0 ? 1 : 0;
	const int32 MyScore = MySlot >= 0 ? GS->GetScore(MySlot) : 0;
	const int32 OppScore = MySlot >= 0 ? GS->GetScore(Other) : 0;
	if (HudText)
	{
		HudText->SetText(FText::FromString(FString::Printf(TEXT("ВРЕМЯ %s   ПУЛИ %d\nВЫ %d   СОПЕРНИК %d"),
			*FormatMatchTime(GS->RemainingTime), Ammo, MyScore, OppScore)));
	}

	if (GS->PopupSerial != LastPopupSerial)
	{
		LastPopupSerial = GS->PopupSerial;
		if (MySlot >= 0 && GS->PopupSlot == MySlot && GS->PopupPoints > 0)
		{
			PopupTimeLeft = 1.6f;
			if (PopupText)
			{
				PopupText->SetText(FText::FromString(FString::Printf(TEXT("+%d"), GS->PopupPoints)));
			}
		}
	}
	if (PopupText)
	{
		if (PopupTimeLeft > 0.0f)
		{
			PopupTimeLeft = FMath::Max(0.0f, PopupTimeLeft - DeltaSeconds);
			const float Alpha = FMath::Clamp(PopupTimeLeft / 0.5f, 0.0f, 1.0f);
			PopupText->SetVisibility(ESlateVisibility::HitTestInvisible);
			PopupText->SetColorAndOpacity(FSlateColor(FLinearColor(1.0f, 0.86f, 0.25f, Alpha)));
		}
		else
		{
			PopupText->SetVisibility(ESlateVisibility::Hidden);
		}
	}
}

// ---------------------------------------------------------------------------
// UEllicArenaMenuWidget
// ---------------------------------------------------------------------------

void UEllicArenaMenuWidget::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	if (!WidgetTree || WidgetTree->RootWidget)
	{
		return;
	}

	UCanvasPanel* Root = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("Root"));
	WidgetTree->RootWidget = Root;

	UBorder* Panel = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("Panel"));
	Panel->SetBrushColor(FLinearColor(0.015f, 0.032f, 0.08f, 0.88f));
	Panel->SetPadding(FMargin(38.0f, 26.0f, 38.0f, 26.0f));
	Panel->SetHorizontalAlignment(HAlign_Fill);
	Panel->SetVerticalAlignment(VAlign_Center);
	if (UCanvasPanelSlot* PanelSlot = Root->AddChildToCanvas(Panel))
	{
		PanelSlot->SetAnchors(FAnchors(0.0f, 0.0f, 1.0f, 1.0f));
		PanelSlot->SetOffsets(FMargin(0.0f));
	}

	UVerticalBox* Main = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("Main"));
	Panel->SetContent(Main);

	const FLinearColor Gold(1.0f, 0.82f, 0.28f, 1.0f);
	const FLinearColor White(0.94f, 0.96f, 1.0f, 1.0f);
	const FLinearColor Ice(0.65f, 0.84f, 1.0f, 1.0f);

	TitleText = MakeArenaText(WidgetTree, TEXT("VRPROTOTYPE"), 46, Gold, true);
	TitleText->SetAutoWrapText(false);
	if (UVerticalBoxSlot* S = Main->AddChildToVerticalBox(TitleText))
	{
		S->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 10.0f));
		S->SetHorizontalAlignment(HAlign_Fill);
	}

	InfoText = MakeArenaText(WidgetTree, TEXT(""), 24, White);
	InfoText->SetAutoWrapText(false);
	if (UVerticalBoxSlot* S = Main->AddChildToVerticalBox(InfoText))
	{
		S->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 16.0f));
		S->SetHorizontalAlignment(HAlign_Fill);
		S->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
	}

	UHorizontalBox* Row = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("ButtonsRow"));
	ButtonsRow = Row;
	if (UVerticalBoxSlot* S = Main->AddChildToVerticalBox(Row))
	{
		S->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 12.0f));
		S->SetHorizontalAlignment(HAlign_Fill);
		S->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
	}

	auto MakeSideButton = [this, Row](const FString& Label, const FLinearColor& Tint, TObjectPtr<UButton>& OutButton, TObjectPtr<UTextBlock>& OutLabel, const FLinearColor& TextColor)
	{
		USizeBox* Box = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
		Box->SetHeightOverride(82.0f);
		UButton* Btn = WidgetTree->ConstructWidget<UButton>(UButton::StaticClass());
		Btn->SetBackgroundColor(Tint);
		UTextBlock* Txt = MakeArenaText(WidgetTree, Label, 34, TextColor, true);
		Txt->SetAutoWrapText(false);
		Btn->SetContent(Txt);
		Box->SetContent(Btn);
		if (UHorizontalBoxSlot* S = Row->AddChildToHorizontalBox(Box))
		{
			S->SetPadding(FMargin(10.0f, 0.0f, 10.0f, 0.0f));
			S->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
			S->SetHorizontalAlignment(HAlign_Fill);
			S->SetVerticalAlignment(VAlign_Center);
		}
		OutButton = Btn;
		OutLabel = Txt;
	};

	MakeSideButton(TEXT("Акулы"), FLinearColor(0.10f, 0.38f, 0.82f, 1.0f), SharksButton, SharksLabel, White);
	MakeSideButton(TEXT("Роботы"), FLinearColor(0.72f, 0.12f, 0.10f, 1.0f), RobotsButton, RobotsLabel, White);

	SharksButton->OnClicked.AddDynamic(this, &UEllicArenaMenuWidget::OnSharksClicked);
	RobotsButton->OnClicked.AddDynamic(this, &UEllicArenaMenuWidget::OnRobotsClicked);

	USizeBox* RBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass(), TEXT("RestartBox"));
	RBox->SetWidthOverride(330.0f);
	RBox->SetHeightOverride(82.0f);
	RestartBox = RBox;
	RestartButton = WidgetTree->ConstructWidget<UButton>(UButton::StaticClass(), TEXT("RestartButton"));
	RestartButton->SetBackgroundColor(FLinearColor(0.88f, 0.56f, 0.08f, 1.0f));
	UTextBlock* RestartLabel = MakeArenaText(WidgetTree, TEXT("Заново"), 34, FLinearColor(0.05f, 0.04f, 0.02f, 1.0f), true);
	RestartLabel->SetAutoWrapText(false);
	RestartButton->SetContent(RestartLabel);
	RBox->SetContent(RestartButton);
	RestartButton->OnClicked.AddDynamic(this, &UEllicArenaMenuWidget::OnRestartClicked);
	if (UVerticalBoxSlot* S = Main->AddChildToVerticalBox(RBox))
	{
		S->SetPadding(FMargin(0.0f, 6.0f, 0.0f, 12.0f));
		S->SetHorizontalAlignment(HAlign_Center);
		S->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
	}

	USizeBox* HomeBox = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
	HomeBox->SetHeightOverride(72.0f);
	MainMenuBox = HomeBox;
	MainMenuButton = WidgetTree->ConstructWidget<UButton>(UButton::StaticClass());
	MainMenuButton->SetBackgroundColor(FLinearColor(0.10f, 0.30f, 0.58f, 1.0f));
	MainMenuButton->SetContent(MakeArenaText(WidgetTree, TEXT("На начальный экран"), 28, White, true));
	MainMenuButton->OnClicked.AddDynamic(this, &UEllicArenaMenuWidget::OnMainMenuClicked);
	HomeBox->SetContent(MainMenuButton);
	if (UVerticalBoxSlot* S = Main->AddChildToVerticalBox(HomeBox))
	{
		S->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 8.0f));
		S->SetHorizontalAlignment(HAlign_Fill);
	}

	HintText = MakeArenaText(WidgetTree, TEXT(""), 20, Ice);
	HintText->SetAutoWrapText(false);
	if (UVerticalBoxSlot* S = Main->AddChildToVerticalBox(HintText))
	{
		S->SetPadding(FMargin(0.0f, 4.0f, 0.0f, 0.0f));
		S->SetHorizontalAlignment(HAlign_Fill);
		S->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
	}
}

bool UEllicArenaMenuWidget::GetSideButtonRect(EEllicSide Side, FBox2D& OutRect) const
{
	UButton* Button = nullptr;
	if (Side == EEllicSide::Sharks)
	{
		Button = SharksButton;
	}
	else if (Side == EEllicSide::Robots)
	{
		Button = RobotsButton;
	}
	if (!Button || !Button->IsVisible() || !Button->GetIsEnabled())
	{
		return false;
	}
	const FGeometry& G = Button->GetCachedGeometry();
	const FVector2D Pos = G.GetAbsolutePosition();
	const FVector2D Size = G.GetLocalSize();
	if (Size.X < 2.0 || Size.Y < 2.0)
	{
		return false;
	}
	OutRect = FBox2D(Pos, Pos + Size);
	return true;
}

bool UEllicArenaMenuWidget::GetRestartButtonRect(FBox2D& OutRect) const
{
	if (!RestartBox || !RestartBox->IsVisible() || !RestartButton || !RestartButton->IsVisible() || !RestartButton->GetIsEnabled())
	{
		return false;
	}
	const FGeometry& G = RestartButton->GetCachedGeometry();
	const FVector2D Pos = G.GetAbsolutePosition();
	const FVector2D Size = G.GetLocalSize();
	if (Size.X < 2.0 || Size.Y < 2.0)
	{
		return false;
	}
	OutRect = FBox2D(Pos, Pos + Size);
	return true;
}

bool UEllicArenaMenuWidget::GetMainMenuButtonRect(FBox2D& OutRect) const
{
	if (!MainMenuBox || !MainMenuBox->IsVisible() || !MainMenuButton || !MainMenuButton->GetIsEnabled())
	{
		return false;
	}
	const FGeometry& G = MainMenuButton->GetCachedGeometry();
	if (G.GetLocalSize().X < 2.0 || G.GetLocalSize().Y < 2.0) return false;
	OutRect = FBox2D(G.GetAbsolutePosition(), G.GetAbsolutePosition() + G.GetLocalSize());
	return true;
}

void UEllicArenaMenuWidget::OnMainMenuClicked()
{
	if (AEllicArenaPlayerController* PC = OwnerPC.Get()) PC->RequestMainMenu();
}

void UEllicArenaMenuWidget::OnSharksClicked()
{
	if (AEllicArenaPlayerController* PC = OwnerPC.Get())
	{
		PC->RequestSelectSide(EEllicSide::Sharks);
	}
}

void UEllicArenaMenuWidget::OnRobotsClicked()
{
	if (AEllicArenaPlayerController* PC = OwnerPC.Get())
	{
		PC->RequestSelectSide(EEllicSide::Robots);
	}
}

void UEllicArenaMenuWidget::OnRestartClicked()
{
	if (AEllicArenaPlayerController* PC = OwnerPC.Get())
	{
		PC->RequestRestartMatch();
	}
}

void UEllicArenaMenuWidget::Refresh(AEllicArenaPlayerController* PC, AEllicArenaGameState* GS)
{
	OwnerPC = PC;
	if (!GS || !PC)
	{
		return;
	}

	const int32 MySlot = PC->GetArenaSlot();
	const EEllicSide MySide = GS->GetSide(MySlot);
	const EEllicSide OppSide = GS->GetSide(MySlot == 0 ? 1 : 0);
	const FString CalibHint = TEXT("Калибровка: зажмите курок левого контроллера,\nнаведите луч на пол и отпустите в нужной точке.\nВо время матча калибровка недоступна.");

	ButtonsRow->SetVisibility(ESlateVisibility::Collapsed);
	RestartBox->SetVisibility(ESlateVisibility::Collapsed);
	MainMenuBox->SetVisibility(ESlateVisibility::Collapsed);
	if (GS->bBossMode)
	{
		if (TitleText) TitleText->SetText(FText::FromString(TEXT("РАУНД ЗАВЕРШЁН")));
		if (InfoText) InfoText->SetText(FText::FromString(TEXT("Новый раунд запускает оператор на ПК.\nОстаньтесь здесь для следующей игры\nили вернитесь на начальный экран.")));
		if (HintText) HintText->SetText(FText::FromString(TEXT("Левый курок — нажать кнопку")));
		MainMenuBox->SetVisibility(ESlateVisibility::Visible);
		return;
	}

	switch (GS->Phase)
	{
	case EEllicArenaPhase::WaitingForPlayers:
	{
		if (TitleText) TitleText->SetText(FText::FromString(TEXT("ОЖИДАНИЕ ВТОРОГО ИГРОКА")));
		if (InfoText) InfoText->SetText(FText::FromString(TEXT("Вы подключены. Подключено игроков: 1 из 2.\nЖдём второго игрока, чтобы выбрать стороны.")));
		if (HintText) HintText->SetText(FText::FromString(CalibHint));
		break;
	}
	case EEllicArenaPhase::SideSelect:
	{
		if (TitleText) TitleText->SetText(FText::FromString(TEXT("ВЫБОР СТОРОНЫ")));
		FString Info = TEXT("Выберите сторону: Акулы — акула-динозавр, Роботы — робот.\nЧужие мобы: +2 очка. Криперы: +1 очко.");
		if (MySide != EEllicSide::None)
		{
			Info += FString::Printf(TEXT("\nВаш выбор: %s. Ждём второго игрока."), *EllicArena::SideName(MySide));
		}
		if (InfoText) InfoText->SetText(FText::FromString(Info));
		if (HintText) HintText->SetText(FText::FromString(CalibHint));

		ButtonsRow->SetVisibility(ESlateVisibility::Visible);
		auto UpdateSide = [MySide, OppSide](UButton* Button, UTextBlock* Label, EEllicSide InSide)
		{
			if (!Button || !Label)
			{
				return;
			}
			const bool bMine = MySide == InSide;
			const bool bTakenByOther = OppSide == InSide;
			const FString Name = EllicArena::SideName(InSide);
			if (bMine)
			{
				Label->SetText(FText::FromString(Name + TEXT(" ✓")));
			}
			else if (bTakenByOther)
			{
				Label->SetText(FText::FromString(Name + TEXT(" (занято)")));
			}
			else
			{
				Label->SetText(FText::FromString(Name));
			}
			Button->SetIsEnabled(!bMine && !bTakenByOther);
		};
		UpdateSide(SharksButton, SharksLabel, EEllicSide::Sharks);
		UpdateSide(RobotsButton, RobotsLabel, EEllicSide::Robots);
		break;
	}
	case EEllicArenaPhase::Playing:
	{
		if (TitleText) TitleText->SetText(FText::FromString(TEXT("МАТЧ ИДЁТ")));
		if (InfoText) InfoText->SetText(FText::FromString(TEXT("")));
		if (HintText) HintText->SetText(FText::FromString(TEXT("")));
		break;
	}
	case EEllicArenaPhase::Finished:
	{
		if (TitleText) TitleText->SetText(FText::FromString(TEXT("МАТЧ ЗАВЕРШЁН")));
		RestartBox->SetVisibility(ESlateVisibility::Visible);
		MainMenuBox->SetVisibility(ESlateVisibility::Visible);
		auto ScoreOfSide = [GS](EEllicSide Side) -> int32
		{
			if (Side == EEllicSide::None) return 0;
			if (GS->Side0 == Side) return GS->Score0;
			if (GS->Side1 == Side) return GS->Score1;
			return 0;
		};
		const int32 SharksScore = ScoreOfSide(EEllicSide::Sharks);
		const int32 RobotsScore = ScoreOfSide(EEllicSide::Robots);
		FString ResultLine;
		if (GS->Score0 == GS->Score1)
		{
			ResultLine = TEXT("Ничья!");
		}
		else
		{
			const int32 WinnerSlot = GS->Score0 > GS->Score1 ? 0 : 1;
			ResultLine = FString::Printf(TEXT("Победа: %s!"), *EllicArena::SideName(GS->GetSide(WinnerSlot)));
		}
		if (InfoText)
		{
			InfoText->SetText(FText::FromString(FString::Printf(TEXT("Счёт: Акулы %d — Роботы %d\n%s\nНажмите «Заново» — новый матч с теми же сторонами."), SharksScore, RobotsScore, *ResultLine)));
		}
		if (HintText)
		{
			HintText->SetText(FText::FromString(TEXT("С Новым годом! 2027")));
		}
		break;
	}
	}
}

// ---------------------------------------------------------------------------
// UEllicSignWidget
// ---------------------------------------------------------------------------

void UEllicSignWidget::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	if (!WidgetTree || WidgetTree->RootWidget)
	{
		return;
	}
	UCanvasPanel* Root = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("Root"));
	WidgetTree->RootWidget = Root;

	UBorder* Plate = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("Plate"));
	Plate->SetBrushColor(FLinearColor(0.015f, 0.03f, 0.08f, 0.62f));
	Plate->SetPadding(FMargin(24.0f, 8.0f, 24.0f, 8.0f));
	Plate->SetHorizontalAlignment(HAlign_Center);
	Plate->SetVerticalAlignment(VAlign_Center);
	if (UCanvasPanelSlot* S = Root->AddChildToCanvas(Plate))
	{
		S->SetAnchors(FAnchors(0.0f, 0.0f, 1.0f, 1.0f));
		S->SetOffsets(FMargin(0.0f));
	}

	UTextBlock* Text = MakeArenaText(WidgetTree, TEXT("С Новым годом! 2027"), 72, FLinearColor(1.0f, 0.84f, 0.30f, 1.0f), true);
	Text->SetAutoWrapText(false);
	Text->SetShadowOffset(FVector2D(3.0f, 3.0f));
	Text->SetShadowColorAndOpacity(FLinearColor(0.0f, 0.0f, 0.0f, 0.85f));
	Plate->SetContent(Text);
}

// ---------------------------------------------------------------------------
// UEllicServerStatusWidget
// ---------------------------------------------------------------------------

void UEllicServerStatusWidget::NativeOnInitialized()
{
	Super::NativeOnInitialized();
	if (!WidgetTree || WidgetTree->RootWidget)
	{
		return;
	}

	UCanvasPanel* Root = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("Root"));
	WidgetTree->RootWidget = Root;

	// Compact overlay panel in the top-left corner: the rest of the screen shows the VRSpectator camera
	// so the server operator can watch the arena and the players.
	UBorder* Panel = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("Panel"));
	Panel->SetBrushColor(FLinearColor(0.02f, 0.045f, 0.10f, 0.80f));
	Panel->SetPadding(FMargin(22.0f, 16.0f, 22.0f, 16.0f));
	Panel->SetHorizontalAlignment(HAlign_Fill);
	Panel->SetVerticalAlignment(VAlign_Top);
	if (UCanvasPanelSlot* PanelSlot = Root->AddChildToCanvas(Panel))
	{
		PanelSlot->SetAnchors(FAnchors(0.0f, 0.0f, 0.0f, 0.0f));
		PanelSlot->SetPosition(FVector2D(18.0f, 18.0f));
		PanelSlot->SetSize(FVector2D(640.0f, 470.0f));
	}

	UVerticalBox* Main = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("Main"));
	Panel->SetContent(Main);

	const FLinearColor Gold(1.0f, 0.82f, 0.28f, 1.0f);
	const FLinearColor White(0.94f, 0.96f, 1.0f, 1.0f);
	const FLinearColor Ice(0.65f, 0.84f, 1.0f, 1.0f);
	const FLinearColor Soft(0.72f, 0.78f, 0.88f, 1.0f);

	auto AddLine = [this, Main](UTextBlock* T, float BottomPad)
	{
		if (UVerticalBoxSlot* S = Main->AddChildToVerticalBox(T))
		{
			S->SetPadding(FMargin(0.0f, 0.0f, 0.0f, BottomPad));
			S->SetHorizontalAlignment(HAlign_Center);
			S->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
		}
	};

	UTextBlock* Title = MakeArenaText(WidgetTree, TEXT("СЕРВЕР ЗАПУЩЕН"), 32, Gold, true);
	Title->SetAutoWrapText(false);
	AddLine(Title, 2.0f);

	UTextBlock* Subtitle = MakeArenaText(WidgetTree, TEXT("vrPrototype · Новогодняя арена · круг 20 метров"), 15, Ice, false);
	Subtitle->SetAutoWrapText(false);
	AddLine(Subtitle, 12.0f);

	PhaseText = MakeArenaText(WidgetTree, TEXT("Фаза: ожидание игроков"), 20, White, true);
	PhaseText->SetAutoWrapText(false);
	AddLine(PhaseText, 8.0f);

	PlayersText = MakeArenaText(WidgetTree, TEXT("Игрок 1: не подключён\nИгрок 2: не подключён"), 16, White, false);
	PlayersText->SetAutoWrapText(false);
	AddLine(PlayersText, 8.0f);

	ScoreText = MakeArenaText(WidgetTree, TEXT("Матч ещё не начался"), 18, Gold, true);
	ScoreText->SetAutoWrapText(false);
	AddLine(ScoreText, 12.0f);

	UTextBlock* Divider = MakeArenaText(WidgetTree, TEXT("────────────────────────────────────────────"), 13, FLinearColor(0.55f, 0.42f, 0.16f, 1.0f), false);
	Divider->SetAutoWrapText(false);
	AddLine(Divider, 8.0f);

	ConnectionText = MakeArenaText(WidgetTree, TEXT(""), 14, Soft, false);
	AddLine(ConnectionText, 8.0f);

	UTextBlock* Footer = MakeArenaText(WidgetTree, TEXT("С Новым годом! 2027"), 17, Ice, true);
	Footer->SetAutoWrapText(false);
	AddLine(Footer, 0.0f);

	// ---- Right-side server control panel: start/stop the match with the mouse ----
	UBorder* ControlPanel = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("ControlPanel"));
	ControlPanel->SetBrushColor(FLinearColor(0.02f, 0.045f, 0.10f, 0.86f));
	ControlPanel->SetPadding(FMargin(18.0f, 16.0f, 18.0f, 16.0f));
	ControlPanel->SetHorizontalAlignment(HAlign_Fill);
	ControlPanel->SetVerticalAlignment(VAlign_Top);
	if (UCanvasPanelSlot* CtrlSlot = Root->AddChildToCanvas(ControlPanel))
	{
		CtrlSlot->SetAnchors(FAnchors(1.0f, 0.0f, 1.0f, 0.0f));
		CtrlSlot->SetAlignment(FVector2D(1.0f, 0.0f));
		CtrlSlot->SetPosition(FVector2D(-18.0f, 18.0f));
		CtrlSlot->SetSize(FVector2D(400.0f, 650.0f));
	}

	UVerticalBox* CtrlBox = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("ControlBox"));
	ControlPanel->SetContent(CtrlBox);

	auto AddCtrlLine = [this, CtrlBox](UTextBlock* T, float BottomPad)
	{
		if (UVerticalBoxSlot* S = CtrlBox->AddChildToVerticalBox(T))
		{
			S->SetPadding(FMargin(0.0f, 0.0f, 0.0f, BottomPad));
			S->SetHorizontalAlignment(HAlign_Center);
			S->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
		}
	};

	UTextBlock* CtrlTitle = MakeArenaText(WidgetTree, TEXT("УПРАВЛЕНИЕ СЕРВЕРОМ"), 23, Gold, true);
	CtrlTitle->SetAutoWrapText(false);
	AddCtrlLine(CtrlTitle, 4.0f);

	UTextBlock* CtrlSub = MakeArenaText(WidgetTree, TEXT("Мышь — кнопки, клавиатура — камера"), 14, Ice, false);
	CtrlSub->SetAutoWrapText(false);
	AddCtrlLine(CtrlSub, 14.0f);

	auto AddCtrlButton = [this, CtrlBox](const FString& Label, const FLinearColor& Tint, const FLinearColor& TextColor, TObjectPtr<UButton>& OutButton)
	{
		USizeBox* Box = WidgetTree->ConstructWidget<USizeBox>(USizeBox::StaticClass());
		Box->SetHeightOverride(66.0f);
		UButton* Btn = WidgetTree->ConstructWidget<UButton>(UButton::StaticClass());
		Btn->SetBackgroundColor(Tint);
		UTextBlock* Txt = MakeArenaText(WidgetTree, Label, 28, TextColor, true);
		Txt->SetAutoWrapText(false);
		Btn->SetContent(Txt);
		Box->SetContent(Btn);
		if (UVerticalBoxSlot* S = CtrlBox->AddChildToVerticalBox(Box))
		{
			S->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 12.0f));
			S->SetHorizontalAlignment(HAlign_Fill);
			S->SetSize(FSlateChildSize(ESlateSizeRule::Automatic));
		}
		OutButton = Btn;
	};

	AddCtrlButton(TEXT("СТАРТ ИГРЫ"), FLinearColor(0.08f, 0.60f, 0.22f, 1.0f), White, StartButton);
	AddCtrlButton(TEXT("СТОП ИГРЫ"), FLinearColor(0.72f, 0.12f, 0.10f, 1.0f), White, StopButton);
	AddCtrlButton(TEXT("ПАНЕЛЬ ЗАЛА"), FLinearColor(0.10f, 0.32f, 0.65f, 1.0f), White, HallButton);
	AddCtrlButton(TEXT("НАЧАЛЬНЫЙ ЭКРАН"), FLinearColor(0.16f, 0.24f, 0.36f, 1.0f), White, MainMenuButton);
	HallButton->OnClicked.AddDynamic(this, &UEllicServerStatusWidget::OnHallClicked);
	MainMenuButton->OnClicked.AddDynamic(this, &UEllicServerStatusWidget::OnMainMenuClicked);
	if (StartButton)
	{
		StartButton->OnClicked.AddDynamic(this, &UEllicServerStatusWidget::OnStartClicked);
	}
	if (StopButton)
	{
		StopButton->OnClicked.AddDynamic(this, &UEllicServerStatusWidget::OnStopClicked);
	}

	UTextBlock* CtrlDivider = MakeArenaText(WidgetTree, TEXT("────────────────────────────"), 12, FLinearColor(0.55f, 0.42f, 0.16f, 1.0f), false);
	CtrlDivider->SetAutoWrapText(false);
	AddCtrlLine(CtrlDivider, 10.0f);

	ControlHintText = MakeArenaText(WidgetTree,
		TEXT("Камера во время игры:\nW/A/S/D — движение\nQ/E — вниз/вверх\nСтрелки — обзор\nShift — быстрее\nR — сброс камеры"),
		15, Soft, false);
	ControlHintText->SetJustification(ETextJustify::Center);
	AddCtrlLine(ControlHintText, 0.0f);
}

void UEllicServerStatusWidget::SetController(AEllicArenaPlayerController* InPC)
{
	OwnerPC = InPC;
}

void UEllicServerStatusWidget::OnStartClicked()
{
	if (AEllicArenaPlayerController* PC = OwnerPC.Get())
	{
		PC->RequestServerStartMatch();
	}
}

void UEllicServerStatusWidget::OnStopClicked()
{
	if (AEllicArenaPlayerController* PC = OwnerPC.Get())
	{
		PC->RequestServerStopMatch();
	}
}

void UEllicServerStatusWidget::OnMainMenuClicked()
{
	if (AEllicArenaPlayerController* PC = OwnerPC.Get()) PC->RequestMainMenu();
}

void UEllicServerStatusWidget::OnHallClicked()
{
	if (AEllicArenaPlayerController* PC = OwnerPC.Get()) PC->RequestOpenBossHall();
}

void UEllicServerStatusWidget::Refresh(AEllicArenaGameState* GS, float DeltaSeconds)
{
	if (!GS)
	{
		return;
	}
	if (!OwnerPC.IsValid())
	{
		OwnerPC = Cast<AEllicArenaPlayerController>(GetOwningPlayer());
	}
	const bool bBoss = GS->bBossMode;
	const FString BossPhase = OwnerPC.IsValid() ? OwnerPC->GetBossRoundPhase() : TEXT("lobby");
	if (HallButton) HallButton->SetVisibility(bBoss ? ESlateVisibility::Visible : ESlateVisibility::Collapsed);
	if (MainMenuButton) MainMenuButton->SetIsEnabled(bBoss
		? (BossPhase == TEXT("lobby") || BossPhase == TEXT("results"))
		: GS->Phase != EEllicArenaPhase::Playing);
	if (UTextBlock* Label = Cast<UTextBlock>(StartButton->GetContent()))
		Label->SetText(FText::FromString(bBoss || GS->Phase == EEllicArenaPhase::Finished ? TEXT("НОВЫЙ РАУНД") : TEXT("СТАРТ ИГРЫ")));
	if (UTextBlock* Label = Cast<UTextBlock>(StopButton->GetContent()))
		Label->SetText(FText::FromString(bBoss && BossPhase == TEXT("results") ? TEXT("В ЛОББИ / СОСТАВ") : TEXT("СТОП ИГРЫ")));
	if (bBoss)
	{
		StartButton->SetIsEnabled(BossPhase == TEXT("lobby") || BossPhase == TEXT("results"));
		StopButton->SetIsEnabled(BossPhase != TEXT("lobby"));
		if (PhaseText) PhaseText->SetText(FText::FromString(BossPhase == TEXT("results") ? TEXT("РАУНД ЗАВЕРШЁН") : TEXT("БОСС ПРОТИВ ЗАЛА")));
		if (PlayersText)
		{
			FString Headsets = FString::Printf(TEXT("Подключено шлемов: %d\n"), GS->NumConnectedPlayers());
			for (int32 PilotIndex = 0; PilotIndex < GS->BossHeadsets.Num(); ++PilotIndex)
				if (GS->BossHeadsets[PilotIndex]) Headsets += FString::Printf(TEXT("ELLIC № %d  "), PilotIndex + 1);
			if (GS->NumConnectedPlayers() == 0) Headsets += TEXT("Нажмите Y слева в каждом шлеме");
			PlayersText->SetText(FText::FromString(Headsets));
		}
		if (ScoreText) ScoreText->SetText(FText::FromString(BossPhase == TEXT("results") ? TEXT("Нажмите «НОВЫЙ РАУНД» справа") : TEXT("Телефоны и результаты — в панели зала")));
		if (ConnectionText) ConnectionText->SetText(FText::FromString(TEXT("«НОВЫЙ РАУНД» — отсчёт 3-2-1 с тем же составом.\n«В ЛОББИ / СОСТАВ» — сменить роли после результатов.\n«ПАНЕЛЬ ЗАЛА» — открыть браузер с QR и настройками.")));
		if (ControlHintText) ControlHintText->SetText(FText::FromString(TEXT("Перезапуск приложения не нужен.\nДля нового раунда оставьте шлем\nподключённым и нажмите кнопку выше.")));
		return;
	}
	if (StartButton)
	{
		const bool bCanStart = GS->NumConnectedPlayers() > 0 && GS->Phase != EEllicArenaPhase::Playing;
		StartButton->SetIsEnabled(bCanStart);
	}
	if (StopButton)
	{
		StopButton->SetIsEnabled(GS->Phase == EEllicArenaPhase::Playing || GS->Phase == EEllicArenaPhase::SideSelect || GS->Phase == EEllicArenaPhase::Finished);
	}

	if (ConnectionText)
	{
		ConnectionText->SetText(FText::FromString(
			TEXT("Сервер работает постоянно: при выходе игроков матч сбрасывается, перезапуск не нужен.\n")
			TEXT("Подключение: в шлемах нажмите Y слева. Калибровка: зажать курок левого контроллера, навести луч на пол, отпустить.")));
	}

	if (PhaseText)
	{
		FString PhaseStr;
		switch (GS->Phase)
		{
		case EEllicArenaPhase::WaitingForPlayers: PhaseStr = TEXT("Фаза: ожидание игроков (нужно 2 шлема)"); break;
		case EEllicArenaPhase::SideSelect: PhaseStr = TEXT("Фаза: игроки выбирают стороны"); break;
		case EEllicArenaPhase::Playing: PhaseStr = TEXT("Фаза: идёт матч"); break;
		case EEllicArenaPhase::Finished: PhaseStr = TEXT("Фаза: матч завершён — ждём «Заново»"); break;
		}
		PhaseText->SetText(FText::FromString(PhaseStr));
	}

	if (PlayersText)
	{
		auto PlayerLine = [GS](int32 InSlot) -> FString
		{
			if (!GS->IsConnected(InSlot))
			{
				return FString::Printf(TEXT("Игрок %d: не подключён"), InSlot + 1);
			}
			const EEllicSide Side = GS->GetSide(InSlot);
			if (Side == EEllicSide::None)
			{
				return FString::Printf(TEXT("Игрок %d: подключён · сторона не выбрана"), InSlot + 1);
			}
			return FString::Printf(TEXT("Игрок %d: подключён · %s"), InSlot + 1, *EllicArena::SideName(Side));
		};
		PlayersText->SetText(FText::FromString(FString::Printf(TEXT("%s\n%s\nПодключено игроков: %d / 2"), *PlayerLine(0), *PlayerLine(1), GS->NumConnectedPlayers())));
	}

	if (ScoreText)
	{
		if (GS->Phase == EEllicArenaPhase::Playing || GS->Phase == EEllicArenaPhase::Finished)
		{
			auto ScoreOfSide = [GS](EEllicSide Side) -> int32
			{
				if (GS->Side0 == Side) return GS->Score0;
				if (GS->Side1 == Side) return GS->Score1;
				return 0;
			};
			const int32 Sharks = ScoreOfSide(EEllicSide::Sharks);
			const int32 Robots = ScoreOfSide(EEllicSide::Robots);
			ScoreText->SetText(FText::FromString(FString::Printf(TEXT("Счёт: Акулы %d — Роботы %d   ·   Осталось %s"), Sharks, Robots, *FormatMatchTime(GS->RemainingTime))));
		}
		else
		{
			ScoreText->SetText(FText::FromString(TEXT("Матч ещё не начался · Счёт: 0 — 0   ·   Таймер: 05:00")));
		}
	}
}
