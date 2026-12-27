#include "EllicMainMenuWidget.h"

#include "Blueprint/WidgetTree.h"
#include "Components/Border.h"
#include "Components/Button.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/HorizontalBox.h"
#include "Components/HorizontalBoxSlot.h"
#include "Components/TextBlock.h"
#include "Components/VerticalBox.h"
#include "Components/VerticalBoxSlot.h"
#include "GameFramework/PlayerController.h"
#include "Interfaces/OnlineSessionInterface.h"
#include "Kismet/GameplayStatics.h"
#include "Online/OnlineSessionNames.h"
#include "OnlineSubsystem.h"
#include "Styling/CoreStyle.h"

UEllicMainMenuWidget::UEllicMainMenuWidget(const FObjectInitializer& ObjectInitializer)
	: Super(ObjectInitializer)
{
}

void UEllicMainMenuWidget::NativeOnInitialized()
{
	Super::NativeOnInitialized();

	UCanvasPanel* Root = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), TEXT("EllicMenuRoot"));
	WidgetTree->RootWidget = Root;

	// Непрозрачный фон на весь экран, чтобы старое меню menupc не просвечивало и не перехватывало клики.
	UBorder* Backdrop = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("EllicMenuBackdrop"));
	Backdrop->SetBrushColor(FLinearColor(0.012f, 0.025f, 0.05f, 1.0f));
	Backdrop->SetVisibility(ESlateVisibility::Visible);
	if (UCanvasPanelSlot* BgSlot = Root->AddChildToCanvas(Backdrop))
	{
		BgSlot->SetAnchors(FAnchors(0.0f, 0.0f, 1.0f, 1.0f));
		BgSlot->SetOffsets(FMargin(0.0f));
	}

	UBorder* Panel = WidgetTree->ConstructWidget<UBorder>(UBorder::StaticClass(), TEXT("EllicMenuPanel"));
	Panel->SetBrushColor(FLinearColor(0.035f, 0.065f, 0.12f, 1.0f));
	Panel->SetPadding(FMargin(34.0f, 28.0f, 34.0f, 28.0f));

	UVerticalBox* Box = WidgetTree->ConstructWidget<UVerticalBox>(UVerticalBox::StaticClass(), TEXT("EllicMenuBox"));
	Panel->SetContent(Box);
	if (UCanvasPanelSlot* PanelSlot = Root->AddChildToCanvas(Panel))
	{
		PanelSlot->SetAnchors(FAnchors(0.5f, 0.5f));
		PanelSlot->SetAlignment(FVector2D(0.5f, 0.5f));
		PanelSlot->SetAutoSize(true);
	}

	auto AddText = [this, Box](const FString& Text, int32 Size, FLinearColor Color, float TopPad, float BottomPad) -> UTextBlock*
	{
		UTextBlock* T = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass());
		T->SetText(FText::FromString(Text));
		T->SetFont(FCoreStyle::GetDefaultFontStyle("Bold", Size));
		T->SetColorAndOpacity(FSlateColor(Color));
		T->SetJustification(ETextJustify::Center);
		if (UVerticalBoxSlot* S = Box->AddChildToVerticalBox(T))
		{
			S->SetPadding(FMargin(0.0f, TopPad, 0.0f, BottomPad));
			S->SetHorizontalAlignment(HAlign_Fill);
		}
		return T;
	};

	AddText(TEXT("ELLIC · vrPrototype"), 30, FLinearColor(0.92f, 0.96f, 1.0f, 1.0f), 0.0f, 4.0f);
	AddText(TEXT("ПК — сервер (Unreal + BossMode server). Шлем — клиент, подключается кнопкой client."), 13,
		FLinearColor(0.62f, 0.75f, 0.92f, 1.0f), 0.0f, 16.0f);

	AddText(TEXT("Режим игры"), 16, FLinearColor(0.8f, 0.88f, 1.0f, 1.0f), 0.0f, 6.0f);

	UHorizontalBox* ModeRow = WidgetTree->ConstructWidget<UHorizontalBox>(UHorizontalBox::StaticClass(), TEXT("EllicModeRow"));
	if (UVerticalBoxSlot* S = Box->AddChildToVerticalBox(ModeRow))
	{
		S->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 12.0f));
		S->SetHorizontalAlignment(HAlign_Fill);
	}

	OldModeButton = MakeButton(TEXT("Старая арена"), 20);
	OldModeButton->OnClicked.AddDynamic(this, &UEllicMainMenuWidget::OnOldModeClicked);
	if (UHorizontalBoxSlot* S = ModeRow->AddChildToHorizontalBox(OldModeButton))
	{
		S->SetPadding(FMargin(0.0f, 0.0f, 6.0f, 0.0f));
		S->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	}

	BossModeButton = MakeButton(TEXT("Босс против зала"), 20);
	BossModeButton->OnClicked.AddDynamic(this, &UEllicMainMenuWidget::OnBossModeClicked);
	if (UHorizontalBoxSlot* S = ModeRow->AddChildToHorizontalBox(BossModeButton))
	{
		S->SetPadding(FMargin(6.0f, 0.0f, 0.0f, 0.0f));
		S->SetSize(FSlateChildSize(ESlateSizeRule::Fill));
	}

	ModeInfoText = AddText(TEXT(""), 14, FLinearColor(0.75f, 0.88f, 1.0f, 1.0f), 0.0f, 14.0f);

	ServerButton = MakeButton(TEXT("server"), 28);
	ServerButton->SetBackgroundColor(FLinearColor(0.06f, 0.58f, 0.24f, 1.0f));
	ServerButton->OnClicked.AddDynamic(this, &UEllicMainMenuWidget::OnServerClicked);
	if (UVerticalBoxSlot* S = Box->AddChildToVerticalBox(ServerButton))
	{
		S->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 10.0f));
		S->SetHorizontalAlignment(HAlign_Fill);
	}

	ClientButton = MakeButton(TEXT("client"), 28);
	ClientButton->SetBackgroundColor(FLinearColor(0.10f, 0.30f, 0.80f, 1.0f));
	ClientButton->OnClicked.AddDynamic(this, &UEllicMainMenuWidget::OnClientClicked);
	if (UVerticalBoxSlot* S = Box->AddChildToVerticalBox(ClientButton))
	{
		S->SetPadding(FMargin(0.0f, 0.0f, 0.0f, 12.0f));
		S->SetHorizontalAlignment(HAlign_Fill);
	}

	AddText(TEXT("ПК: выберите режим и нажмите server.  Шлем: нажмите client — подключение к серверу ПК."), 12,
		FLinearColor(0.58f, 0.7f, 0.86f, 1.0f), 0.0f, 8.0f);

	StatusText = AddText(TEXT(""), 14, FLinearColor(1.0f, 0.84f, 0.45f, 1.0f), 0.0f, 0.0f);

	UpdateModeUI();
}

void UEllicMainMenuWidget::NativeConstruct()
{
	Super::NativeConstruct();
	// Меню должно быть кликабельно мышью на ПК и доступно для UMG-ввода в шлеме.
	if (APlayerController* PC = GetOwningPlayer())
	{
		PC->bShowMouseCursor = true;
		FInputModeGameAndUI Mode;
		Mode.SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
		Mode.SetHideCursorDuringCapture(false);
		PC->SetInputMode(Mode);
	}
}

UButton* UEllicMainMenuWidget::MakeButton(const FString& Label, int32 FontSize)
{
	UButton* Btn = WidgetTree->ConstructWidget<UButton>(UButton::StaticClass());
	Btn->SetBackgroundColor(FLinearColor(0.08f, 0.13f, 0.22f, 1.0f));
	UTextBlock* Txt = WidgetTree->ConstructWidget<UTextBlock>(UTextBlock::StaticClass());
	Txt->SetText(FText::FromString(Label));
	Txt->SetFont(FCoreStyle::GetDefaultFontStyle("Bold", FontSize));
	Txt->SetColorAndOpacity(FSlateColor(FLinearColor::White));
	Txt->SetJustification(ETextJustify::Center);
	Btn->SetContent(Txt);
	return Btn;
}

void UEllicMainMenuWidget::UpdateModeUI()
{
	if (OldModeButton)
	{
		OldModeButton->SetBackgroundColor(bBossSelected ? FLinearColor(0.08f, 0.13f, 0.22f, 1.0f) : FLinearColor(0.10f, 0.40f, 0.85f, 1.0f));
	}
	if (BossModeButton)
	{
		BossModeButton->SetBackgroundColor(bBossSelected ? FLinearColor(0.10f, 0.40f, 0.85f, 1.0f) : FLinearColor(0.08f, 0.13f, 0.22f, 1.0f));
	}
	if (ModeInfoText)
	{
		ModeInfoText->SetText(FText::FromString(bBossSelected
			? TEXT("Выбран режим: Босс против зала (копия BossArena + HTML-зал)")
			: TEXT("Выбран режим: Старая арена (карта /Game/tester)")));
	}
}

void UEllicMainMenuWidget::SetStatus(const FString& Text, bool bError)
{
	if (StatusText)
	{
		StatusText->SetText(FText::FromString(Text));
		StatusText->SetColorAndOpacity(FSlateColor(bError ? FLinearColor(1.0f, 0.45f, 0.45f, 1.0f) : FLinearColor(1.0f, 0.84f, 0.45f, 1.0f)));
	}
}

void UEllicMainMenuWidget::SetBusy(bool bInBusy)
{
	bBusy = bInBusy;
	if (ServerButton)
	{
		ServerButton->SetIsEnabled(!bBusy);
	}
	if (ClientButton)
	{
		ClientButton->SetIsEnabled(!bBusy);
	}
}

void UEllicMainMenuWidget::OnOldModeClicked()
{
	if (bBusy) { return; }
	bBossSelected = false;
	UpdateModeUI();
}

void UEllicMainMenuWidget::OnBossModeClicked()
{
	if (bBusy) { return; }
	bBossSelected = true;
	UpdateModeUI();
}

void UEllicMainMenuWidget::OnServerClicked()
{
	if (bBusy) { return; }
	bBossPending = bBossSelected;
	SetBusy(true);
	SetStatus(bBossSelected ? TEXT("Создание сервера «Босс против зала»...") : TEXT("Создание сервера «Старая арена»..."));
	CreateServerSession();
}

void UEllicMainMenuWidget::OnClientClicked()
{
	if (bBusy) { return; }
	SetBusy(true);
	SetStatus(TEXT("Поиск сервера в локальной сети..."));
	FindServerSession();
}

void UEllicMainMenuWidget::CreateServerSession()
{
	IOnlineSubsystem* Online = IOnlineSubsystem::Get();
	IOnlineSessionPtr Sessions = Online ? Online->GetSessionInterface() : nullptr;
	if (!Sessions.IsValid())
	{
		SetBusy(false);
		SetStatus(TEXT("OnlineSubsystem недоступен — не удалось создать сервер."), true);
		return;
	}
	if (Sessions->GetNamedSession(NAME_GameSession))
	{
		Sessions->DestroySession(NAME_GameSession);
	}
	FOnlineSessionSettings Settings;
	Settings.NumPublicConnections = 3;
	Settings.bShouldAdvertise = true;
	Settings.bAllowJoinInProgress = true;
	Settings.bIsLANMatch = true;
	Settings.bUsesPresence = false;
	Settings.bAllowJoinViaPresence = false;
	Settings.bAllowInvites = false;
	CreateDelegateHandle = Sessions->AddOnCreateSessionCompleteDelegate_Handle(
		FOnCreateSessionCompleteDelegate::CreateUObject(this, &UEllicMainMenuWidget::OnCreateSessionComplete));
	if (!Sessions->CreateSession(0, NAME_GameSession, Settings))
	{
		Sessions->ClearOnCreateSessionCompleteDelegate_Handle(CreateDelegateHandle);
		SetBusy(false);
		SetStatus(TEXT("Не удалось создать сессию сервера. Попробуйте ещё раз."), true);
	}
}

void UEllicMainMenuWidget::OnCreateSessionComplete(FName SessionName, bool bWasSuccessful)
{
	IOnlineSubsystem* Online = IOnlineSubsystem::Get();
	IOnlineSessionPtr Sessions = Online ? Online->GetSessionInterface() : nullptr;
	if (Sessions.IsValid())
	{
		Sessions->ClearOnCreateSessionCompleteDelegate_Handle(CreateDelegateHandle);
		if (bWasSuccessful)
		{
			StartDelegateHandle = Sessions->AddOnStartSessionCompleteDelegate_Handle(
				FOnStartSessionCompleteDelegate::CreateUObject(this, &UEllicMainMenuWidget::OnStartSessionComplete));
			if (Sessions->StartSession(SessionName))
			{
				return;
			}
			Sessions->ClearOnStartSessionCompleteDelegate_Handle(StartDelegateHandle);
		}
	}
	SetBusy(false);
	SetStatus(TEXT("Не удалось запустить сессию сервера. Попробуйте ещё раз."), true);
}

void UEllicMainMenuWidget::OnStartSessionComplete(FName /*SessionName*/, bool bWasSuccessful)
{
	if (IOnlineSubsystem* Online = IOnlineSubsystem::Get())
	{
		if (IOnlineSessionPtr Sessions = Online->GetSessionInterface())
		{
			Sessions->ClearOnStartSessionCompleteDelegate_Handle(StartDelegateHandle);
		}
	}
	if (!bWasSuccessful)
	{
		SetBusy(false);
		SetStatus(TEXT("Не удалось запустить сессию сервера. Попробуйте ещё раз."), true);
		return;
	}
	ShowModeMap();
}

void UEllicMainMenuWidget::ShowModeMap()
{
	SetStatus(TEXT("Сессия создана, загрузка карты..."));
	const FName MapName = bBossPending ? FName(TEXT("/Game/levels/BossArena")) : FName(TEXT("/Game/tester"));
	UGameplayStatics::OpenLevel(this, MapName, true, TEXT("listen"));
}

void UEllicMainMenuWidget::FindServerSession()
{
	IOnlineSubsystem* Online = IOnlineSubsystem::Get();
	IOnlineSessionPtr Sessions = Online ? Online->GetSessionInterface() : nullptr;
	if (!Sessions.IsValid())
	{
		SetBusy(false);
		SetStatus(TEXT("OnlineSubsystem недоступен — поиск сервера невозможен."), true);
		return;
	}
	SessionSearch = MakeShared<FOnlineSessionSearch>();
	SessionSearch->MaxSearchResults = 20;
	SessionSearch->bIsLanQuery = true;
	SessionSearch->QuerySettings.Set(SEARCH_PRESENCE, false, EOnlineComparisonOp::Equals);
	FindDelegateHandle = Sessions->AddOnFindSessionsCompleteDelegate_Handle(
		FOnFindSessionsCompleteDelegate::CreateUObject(this, &UEllicMainMenuWidget::OnFindSessionsComplete));
	if (!Sessions->FindSessions(0, SessionSearch.ToSharedRef()))
	{
		Sessions->ClearOnFindSessionsCompleteDelegate_Handle(FindDelegateHandle);
		SetBusy(false);
		SetStatus(TEXT("Не удалось запустить поиск сервера."), true);
	}
}

void UEllicMainMenuWidget::OnFindSessionsComplete(bool bWasSuccessful)
{
	IOnlineSubsystem* Online = IOnlineSubsystem::Get();
	IOnlineSessionPtr Sessions = Online ? Online->GetSessionInterface() : nullptr;
	if (Sessions.IsValid())
	{
		Sessions->ClearOnFindSessionsCompleteDelegate_Handle(FindDelegateHandle);
	}
	if (!bWasSuccessful || !SessionSearch.IsValid() || SessionSearch->SearchResults.Num() == 0)
	{
		SetBusy(false);
		SetStatus(TEXT("Сервер не найден. На ПК нажмите server, затем повторите client."), true);
		return;
	}
	if (!Sessions.IsValid())
	{
		SetBusy(false);
		SetStatus(TEXT("Не удалось подключиться к серверу."), true);
		return;
	}
	SetStatus(TEXT("Сервер найден, подключение..."));
	JoinDelegateHandle = Sessions->AddOnJoinSessionCompleteDelegate_Handle(
		FOnJoinSessionCompleteDelegate::CreateUObject(this, &UEllicMainMenuWidget::OnJoinSessionComplete));
	if (!Sessions->JoinSession(0, NAME_GameSession, SessionSearch->SearchResults[0]))
	{
		Sessions->ClearOnJoinSessionCompleteDelegate_Handle(JoinDelegateHandle);
		SetBusy(false);
		SetStatus(TEXT("Не удалось войти в сессию. Повторите client."), true);
	}
}

void UEllicMainMenuWidget::OnJoinSessionComplete(FName SessionName, EOnJoinSessionCompleteResult::Type Result)
{
	IOnlineSubsystem* Online = IOnlineSubsystem::Get();
	IOnlineSessionPtr Sessions = Online ? Online->GetSessionInterface() : nullptr;
	if (Sessions.IsValid())
	{
		Sessions->ClearOnJoinSessionCompleteDelegate_Handle(JoinDelegateHandle);
	}
	if (Result == EOnJoinSessionCompleteResult::Success && Sessions.IsValid())
	{
		FString ConnectString;
		if (Sessions->GetResolvedConnectString(SessionName, ConnectString) && !ConnectString.IsEmpty())
		{
			StartClientTravel(ConnectString);
			return;
		}
	}
	SetBusy(false);
	SetStatus(TEXT("Не удалось войти в сессию. Повторите client."), true);
}

void UEllicMainMenuWidget::StartClientTravel(const FString& ConnectString)
{
	SetStatus(TEXT("Подключение к серверу ПК..."));
	if (APlayerController* PC = GetOwningPlayer())
	{
		PC->ClientTravel(ConnectString, TRAVEL_Absolute);
	}
}
