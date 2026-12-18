#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "EllicGraphWidget.generated.h"

class AEllicTelemetryActor;

enum class EEllicRowType : uint8 { Group, Line, Lane, Errs };

struct FEllicRowDef
{
	EEllicRowType Type = EEllicRowType::Group;
	int32 Var = INDEX_NONE;    // индекс переменной (Line, Lane)
	int32 Chart = INDEX_NONE;  // индекс графика ошибок (Errs)
	FString Title;
	float H = 0.f;
	float Y = 0.f;             // смещение строки от начала списка
};

/**
 * Графики телеметрии ELLIC: порт EllicBleTelemetryBrowser.html.
 * Рисует всё в NativePaint (без UMG-дочерних виджетов).
 * Колесо мыши = прокрутка, наведение = перекрестие со значениями.
 */
UCLASS()
class VRPROTOTYPE_API UEllicGraphWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	/** Если не задан, ищется на уровне автоматически */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "ELLIC|Graph")
	TObjectPtr<AEllicTelemetryActor> TelemetryActor;

	/** Окно по времени, сек. 0 = всё */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "ELLIC|Graph")
	float WindowSeconds = 60.f;

	UFUNCTION(BlueprintCallable, Category = "ELLIC|Graph")
	void SetWindowSeconds(float Seconds) { WindowSeconds = FMath::Max(0.f, Seconds); }

	UFUNCTION(BlueprintCallable, Category = "ELLIC|Graph")
	void SetPaused(bool bInPaused);

	UFUNCTION(BlueprintPure, Category = "ELLIC|Graph")
	bool IsPaused() const { return bPaused; }

	/** Очистить историю */
	UFUNCTION(BlueprintCallable, Category = "ELLIC|Graph")
	void ClearData();

protected:
	virtual void NativeConstruct() override;
	virtual void NativeTick(const FGeometry& MyGeometry, float InDeltaTime) override;
	virtual int32 NativePaint(const FPaintArgs& Args, const FGeometry& AllottedGeometry,
		const FSlateRect& MyCullingRect, FSlateWindowElementList& OutDrawElements,
		int32 LayerId, const FWidgetStyle& InWidgetStyle, bool bParentEnabled) const override;
	virtual FReply NativeOnMouseMove(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;
	virtual void NativeOnMouseLeave(const FPointerEvent& InMouseEvent) override;
	virtual FReply NativeOnMouseWheel(const FGeometry& InGeometry, const FPointerEvent& InMouseEvent) override;

private:
	void BuildRows();

	TArray<FEllicRowDef> Rows;
	float TotalH = 0.f;
	float ViewH = 0.f;
	float HoverX = -1.f;
	float FindTimer = 0.f;
	bool bPaused = false;
	double PausedEnd = 0.0;
	mutable float ScrollY = 0.f;
};