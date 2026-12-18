#include "EllicBluetoothManager.h"

#include "BleUtilitiesBPL.h"
#include "EllicTelemetryActor.h"
#include "EngineUtils.h"
#include "HAL/PlatformTime.h"
#include "TimerManager.h"

#if PLATFORM_ANDROID
#include "AndroidPermissionCallbackProxy.h"
#include "AndroidPermissionFunctionLibrary.h"
#endif

namespace
{
	const TCHAR* DefaultTelemetryServiceUUID = TEXT("6e400001-b5a3-f393-e0a9-e50e24dcca9e");
	constexpr float WatchdogIntervalSeconds = 0.5f;
}

AEllicBluetoothManager::AEllicBluetoothManager()
{
	PrimaryActorTick.bCanEverTick = false;

	// Плагин BleUtilities создаёт Java-менеджер на каждый UUID. Пустой массив
	// приводил к обращению к begin() пустой карты на Android.
	if (ServiceUUIDs.Num() == 0)
	{
		ServiceUUIDs.Add(DefaultTelemetryServiceUUID);
	}
}

void AEllicBluetoothManager::BeginPlay()
{
	Super::BeginPlay();
	StartBluetooth();
}

void AEllicBluetoothManager::EndPlay(const EEndPlayReason::Type EndPlayReason)
{
	if (GetWorld())
	{
		GetWorld()->GetTimerManager().ClearTimer(SubscribeTimerHandle);
		GetWorld()->GetTimerManager().ClearTimer(WatchdogTimerHandle);
		GetWorld()->GetTimerManager().ClearTimer(RetryTimerHandle);
	}

	if (bIsConnected && BLEManager && SelectedDevice)
	{
		FOnDeviceDisconnectedDelegate Disconnected;
		FOnDisconnectionErrorDelegate DisconnectionError;
		BLEManager->DisconnectDevice(SelectedDevice, Disconnected, DisconnectionError);
	}

	bIsConnected = false;
	bIsScanning = false;
	bSubscribed = false;

	Super::EndPlay(EndPlayReason);
}

void AEllicBluetoothManager::StartBluetooth()
{
	if (GetWorld())
	{
		GetWorld()->GetTimerManager().ClearTimer(RetryTimerHandle);
	}

#if PLATFORM_ANDROID
	// На Android 6+ сканирование BLE требует runtime-разрешения на геолокацию.
	// На Pico 4 (Android 10) без него сканер молча не находит устройства.
	static const TCHAR* LocationPermission = TEXT("android.permission.ACCESS_FINE_LOCATION");
	if (!UAndroidPermissionFunctionLibrary::CheckPermission(LocationPermission))
	{
		PermissionCallbackProxy = UAndroidPermissionFunctionLibrary::AcquirePermissions({ LocationPermission });
		if (PermissionCallbackProxy)
		{
			PermissionCallbackProxy->OnPermissionsGrantedDynamicDelegate.AddDynamic(
				this, &AEllicBluetoothManager::HandlePermissionsGranted);
			SetStatus(TEXT("Requesting location permission for BLE..."));
			return;
		}
	}
#endif

	StartBluetoothInternal();
}

void AEllicBluetoothManager::HandlePermissionsGranted(const TArray<FString>& Permissions,
	const TArray<bool>& GrantResults)
{
	bool bAllGranted = GrantResults.Num() > 0;
	for (const bool bGranted : GrantResults)
	{
		bAllGranted &= bGranted;
	}

	if (!bAllGranted)
	{
		SetStatus(TEXT("BLE permission denied"));
		return;
	}

	SetStatus(TEXT("BLE permission granted"));
	StartBluetoothInternal();
}

void AEllicBluetoothManager::StartBluetoothInternal()
{
	if (!BLEManager)
	{
		if (ServiceUUIDs.Num() == 0)
		{
			ServiceUUIDs.Add(DefaultTelemetryServiceUUID);
		}
		BLEManager = UBleUtilitiesUtilsBPL::CreateBLEManager(ServiceUUIDs);
	}

	if (!BLEManager)
	{
		SetStatus(TEXT("BLE manager creation failed"));
		return;
	}

	if (!BLEManager->CheckBleSupport())
	{
		SetStatus(TEXT("BLE is not supported"));
		return;
	}

	if (!BLEManager->IsBluetoothEnabled())
	{
		SetStatus(TEXT("Bluetooth is disabled; enabling..."));
		BLEManager->SetBluetoothState(true);
		if (GetWorld())
		{
			GetWorld()->GetTimerManager().SetTimer(
				RetryTimerHandle, this, &AEllicBluetoothManager::StartBluetooth, 1.0f, false);
		}
		return;
	}

	SelectedDevice = nullptr;
	bIsConnected = false;
	bSubscribed = false;
	bIsScanning = false;
	StopWatchdog();

	StartScan();
}

void AEllicBluetoothManager::StopBluetooth()
{
	if (GetWorld())
	{
		GetWorld()->GetTimerManager().ClearTimer(SubscribeTimerHandle);
		GetWorld()->GetTimerManager().ClearTimer(RetryTimerHandle);
	}
	StopWatchdog();

	if (BLEManager)
	{
		BLEManager->StopScan();
	}

	if (bIsConnected && BLEManager && SelectedDevice)
	{
		FOnDeviceDisconnectedDelegate Disconnected;
		FOnDisconnectionErrorDelegate DisconnectionError;
		BLEManager->DisconnectDevice(SelectedDevice, Disconnected, DisconnectionError);
	}

	ResetTelemetryActor();

	bIsConnected = false;
	bIsScanning = false;
	bSubscribed = false;
	SelectedDevice = nullptr;
	SetStatus(TEXT("Bluetooth stopped"));
}

void AEllicBluetoothManager::StartScan()
{
	if (!BLEManager || bIsScanning || bIsConnected)
	{
		return;
	}

	bIsScanning = true;
	FOnDeviceFoundDelegate DeviceFound;
	DeviceFound.BindUFunction(this, TEXT("HandleDeviceFound"));
	BLEManager->ScanForDevices(DeviceFound);
	SetStatus(TEXT("Scanning"));
}

void AEllicBluetoothManager::HandleDeviceFound(TScriptInterface<IBLEDeviceInterface> Device)
{
	if (!bAutoConnect || !Device || SelectedDevice || bIsConnected)
	{
		return;
	}

	const FString DeviceName = Device->GetDeviceName();
	SetStatus(FString::Printf(TEXT("Found: %s"), *DeviceName));

	if (!TargetDeviceName.IsEmpty() && !DeviceName.Contains(TargetDeviceName, ESearchCase::IgnoreCase))
	{
		return;
	}

	SelectedDevice = Device;
	bIsScanning = false;
	BLEManager->StopScan();

	FOnDeviceConnectedDelegate Connected;
	Connected.BindUFunction(this, TEXT("HandleConnected"));

	FOnConnectionErrorDelegate ConnectionError;
	ConnectionError.BindUFunction(this, TEXT("HandleConnectionError"));

	SetStatus(FString::Printf(TEXT("Connecting: %s"), *DeviceName));
	BLEManager->ConnectToDevice(SelectedDevice, Connected, ConnectionError);
}

void AEllicBluetoothManager::HandleConnected()
{
	bIsConnected = true;
	bIsScanning = false;
	bSubscribed = false;
	NoDataTicks = 0;
	LastDataTimeSeconds = FPlatformTime::Seconds();

	SetStatus(TEXT("Connected"));

	// Новое соединение - новый поток: выбрасываем недособранные строки и старые данные.
	ResetTelemetryActor();
	StartWatchdog();

	if (GetWorld())
	{
		GetWorld()->GetTimerManager().SetTimer(
			SubscribeTimerHandle,
			this,
			&AEllicBluetoothManager::SubscribeToTelemetry,
			SubscribeDelaySeconds,
			false);
	}
}

void AEllicBluetoothManager::HandleConnectionError(FString Error)
{
	bIsConnected = false;
	bIsScanning = false;
	bSubscribed = false;
	SelectedDevice = nullptr;
	StopWatchdog();

	SetStatus(FString::Printf(TEXT("Connection error: %s"), *Error));

	if (GetWorld())
	{
		GetWorld()->GetTimerManager().SetTimer(
			RetryTimerHandle, this, &AEllicBluetoothManager::StartScan, ReconnectDelaySeconds, false);
	}
}

void AEllicBluetoothManager::SubscribeToTelemetry()
{
	if (!bIsConnected || !SelectedDevice)
	{
		return;
	}

	FOnNotificationReceivedDelegate Received;
	Received.BindUFunction(this, TEXT("HandleNotificationData"));

	FOnNotificationErrorDelegate NotificationError;
	NotificationError.BindUFunction(this, TEXT("HandleNotificationError"));

	SelectedDevice->SubscribeForNotifications(
		Received,
		NotificationError,
		NotificationCharacteristicUUID,
		false);

	bSubscribed = true;
	LastDataTimeSeconds = FPlatformTime::Seconds();
	NoDataTicks = 0;
	SetStatus(TEXT("Telemetry subscribed"));
}

void AEllicBluetoothManager::HandleNotificationData(const TArray<uint8>& Data)
{
	if (Data.Num() == 0)
	{
		return;
	}

	LastDataTimeSeconds = FPlatformTime::Seconds();
	NoDataTicks = 0;

	if (AEllicTelemetryActor* Actor = FindTelemetryActor())
	{
		Actor->FeedBleBytes(Data);
	}
}

void AEllicBluetoothManager::HandleNotificationError(FString Error)
{
	SetStatus(FString::Printf(TEXT("BLE notification error: %s"), *Error));
}

void AEllicBluetoothManager::StartWatchdog()
{
	if (!GetWorld())
	{
		return;
	}

	GetWorld()->GetTimerManager().SetTimer(
		WatchdogTimerHandle, this, &AEllicBluetoothManager::WatchdogTick,
		WatchdogIntervalSeconds, true);
}

void AEllicBluetoothManager::StopWatchdog()
{
	if (GetWorld())
	{
		GetWorld()->GetTimerManager().ClearTimer(WatchdogTimerHandle);
	}
}

void AEllicBluetoothManager::WatchdogTick()
{
	if (!bIsConnected)
	{
		if (!bIsScanning && GetWorld() &&
			!GetWorld()->GetTimerManager().IsTimerActive(RetryTimerHandle))
		{
			StartScan();
		}
		return;
	}

	if (!SelectedDevice || !SelectedDevice->IsConnected())
	{
		SetStatus(TEXT("Device disconnected"));
		HandleDisconnected();
		return;
	}

	const double Now = FPlatformTime::Seconds();
	if (Now - LastDataTimeSeconds > DataTimeoutSeconds)
	{
		++NoDataTicks;

		if (NoDataTicks == 1)
		{
			SetStatus(TEXT("No telemetry; resubscribing..."));
			SubscribeToTelemetry();
		}
		else if (NoDataTicks >= 4)
		{
			SetStatus(TEXT("Telemetry timeout; reconnecting..."));
			HandleDisconnected();
		}
	}
	else
	{
		NoDataTicks = 0;
	}
}

void AEllicBluetoothManager::HandleDisconnected()
{
	if (GetWorld())
	{
		GetWorld()->GetTimerManager().ClearTimer(SubscribeTimerHandle);
		GetWorld()->GetTimerManager().ClearTimer(RetryTimerHandle);
	}
	StopWatchdog();

	ResetTelemetryActor();

	if (bIsConnected && BLEManager && SelectedDevice)
	{
		FOnDeviceDisconnectedDelegate Disconnected;
		FOnDisconnectionErrorDelegate DisconnectionError;
		BLEManager->DisconnectDevice(SelectedDevice, Disconnected, DisconnectionError);
	}

	bIsConnected = false;
	bIsScanning = false;
	bSubscribed = false;
	SelectedDevice = nullptr;

	SetStatus(TEXT("Disconnected; scanning..."));

	if (GetWorld())
	{
		GetWorld()->GetTimerManager().SetTimer(
			RetryTimerHandle, this, &AEllicBluetoothManager::StartScan, ReconnectDelaySeconds, false);
	}
}

AEllicTelemetryActor* AEllicBluetoothManager::FindTelemetryActor()
{
	if (TelemetryActor.IsValid())
	{
		return TelemetryActor.Get();
	}

	if (!GetWorld())
	{
		return nullptr;
	}

	for (TActorIterator<AEllicTelemetryActor> It(GetWorld()); It; ++It)
	{
		TelemetryActor = *It;
		return TelemetryActor.Get();
	}

	return nullptr;
}

void AEllicBluetoothManager::ResetTelemetryActor()
{
	if (AEllicTelemetryActor* Actor = FindTelemetryActor())
	{
		Actor->NotifyConnectionLost();
	}
}

void AEllicBluetoothManager::SetStatus(const FString& Status)
{
	UE_LOG(LogTemp, Log, TEXT("[ELLIC BLE] %s"), *Status);
	OnStatusChanged.Broadcast(Status);
}
