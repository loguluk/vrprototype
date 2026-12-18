#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "Interface/BLEManagerInterface.h"
#include "Interface/BLEDeviceInterface.h"
#include "AndroidPermissionCallbackProxy.h"
#include "EllicBluetoothManager.generated.h"

class AEllicTelemetryActor;

DECLARE_DYNAMIC_MULTICAST_DELEGATE_OneParam(FEllicBluetoothStatus, FString, Status);

UCLASS()
class VRPROTOTYPE_API AEllicBluetoothManager : public AActor
{
	GENERATED_BODY()

public:
	AEllicBluetoothManager();

	virtual void BeginPlay() override;
	virtual void EndPlay(const EEndPlayReason::Type EndPlayReason) override;

	UFUNCTION(BlueprintCallable, Category = "ELLIC|Bluetooth")
	void StartBluetooth();

	UFUNCTION(BlueprintCallable, Category = "ELLIC|Bluetooth")
	void StopBluetooth();

	UPROPERTY(BlueprintAssignable, Category = "ELLIC|Bluetooth")
	FEllicBluetoothStatus OnStatusChanged;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "ELLIC|Bluetooth")
	FString TargetDeviceName = TEXT("ELLIC");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "ELLIC|Bluetooth")
	TArray<FString> ServiceUUIDs;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "ELLIC|Bluetooth")
	FString NotificationCharacteristicUUID = TEXT("6e400003-b5a3-f393-e0a9-e50e24dcca9e");

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "ELLIC|Bluetooth")
	float SubscribeDelaySeconds = 1.0f;

	/** Сколько секунд без уведомлений считаем потерей связи. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "ELLIC|Bluetooth")
	float DataTimeoutSeconds = 1.5f;

	/** Пауза перед повторным сканированием после ошибки. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "ELLIC|Bluetooth")
	float ReconnectDelaySeconds = 1.0f;

	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "ELLIC|Bluetooth")
	bool bAutoConnect = true;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Bluetooth")
	bool bIsConnected = false;

	UPROPERTY(BlueprintReadOnly, Category = "ELLIC|Bluetooth")
	bool bIsScanning = false;

private:
	void StartBluetoothInternal();
	void StartScan();
	void StartWatchdog();
	void StopWatchdog();
	void WatchdogTick();
	void HandleDisconnected();

	AEllicTelemetryActor* FindTelemetryActor();
	void ResetTelemetryActor();

	UFUNCTION()
	void HandleDeviceFound(TScriptInterface<IBLEDeviceInterface> Device);

	UFUNCTION()
	void HandleConnected();

	UFUNCTION()
	void HandleConnectionError(FString Error);

	UFUNCTION()
	void HandleNotificationData(const TArray<uint8>& Data);

	UFUNCTION()
	void HandleNotificationError(FString Error);

	UFUNCTION()
	void HandlePermissionsGranted(const TArray<FString>& Permissions, const TArray<bool>& GrantResults);

	void SubscribeToTelemetry();
	void SetStatus(const FString& Status);

	TScriptInterface<IBLEManagerInterface> BLEManager;
	TScriptInterface<IBLEDeviceInterface> SelectedDevice;
	TWeakObjectPtr<AEllicTelemetryActor> TelemetryActor;

	FTimerHandle SubscribeTimerHandle;
	FTimerHandle WatchdogTimerHandle;
	FTimerHandle RetryTimerHandle;

	double LastDataTimeSeconds = 0.0;
	int32 NoDataTicks = 0;
	bool bSubscribed = false;

	UPROPERTY()
	TObjectPtr<UAndroidPermissionCallbackProxy> PermissionCallbackProxy;
};
