#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "EllicBossWidgets.generated.h"

class UTextBlock;
class UProgressBar;
class UBorder;

/**
 * Мировой виджет над головой охотника: имя, полоска HP и статус (щит / возрождение через 10 с).
 * Виден и на ПК-сервере (наблюдатель), и в шлеме-клиенте — всем участникам.
 */
UCLASS()
class VRPROTOTYPE_API UEllicHunterBarWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	void SetHunterData(const FString& InName, int32 InHp, int32 InMaxHp, bool bInAlive, float InRespawnIn, float InProtectIn);

protected:
	virtual void NativeOnInitialized() override;

private:
	UPROPERTY() TObjectPtr<UTextBlock> NameText;
	UPROPERTY() TObjectPtr<UProgressBar> HpBar;
	UPROPERTY() TObjectPtr<UTextBlock> StatusText;
};

struct FBossCabinState;

/**
 * Приборная панель в кабине пилота ELLIC (шлем): цель раунда, броня/корпус полосками,
 * лимит патронов (магазин), предупреждения «пусто»/«огонь только на ходу», счёт и время.
 */
UCLASS()
class VRPROTOTYPE_API UEllicBossCabinWidget : public UUserWidget
{
	GENERATED_BODY()

public:
	void RefreshCabin(const FBossCabinState& S);

protected:
	virtual void NativeOnInitialized() override;

private:
	UPROPERTY() TObjectPtr<UTextBlock> TitleText;
	UPROPERTY() TObjectPtr<UTextBlock> TimerText;
	UPROPERTY() TObjectPtr<UTextBlock> ObjectiveText;
	UPROPERTY() TObjectPtr<UTextBlock> ArmorText;
	UPROPERTY() TObjectPtr<UProgressBar> ArmorBar;
	UPROPERTY() TObjectPtr<UTextBlock> HullText;
	UPROPERTY() TObjectPtr<UProgressBar> HullBar;
	UPROPERTY() TObjectPtr<UTextBlock> AmmoText;
	UPROPERTY() TObjectPtr<UProgressBar> AmmoBar;
	UPROPERTY() TObjectPtr<UTextBlock> AmmoWarnText;
	UPROPERTY() TObjectPtr<UTextBlock> StateText;
	UPROPERTY() TObjectPtr<UTextBlock> ScoreText;
};
