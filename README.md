# vrPrototype

VR-прототип кабины мехбота для **Pico 4** на **Unreal Engine 5.3** с BLE-телеметрией от ESP32 и интеграцией **UnrealOpenCode** для работы с проектом из OpenCode.

## Как запустить игру

1. **Разворачиваем сервер на компьютере:** открываем папку `Windows` и запускаем игру. В игре нажимаем Win и быстро кликаем на зелёную кнопку — сервер запущен.
2. **На шлеме** встаём в начало комнаты и заходим: **Настройки → Основные → Граница игры → Настроить уровень пола**. Настраиваем уровень пола и смотрим вглубь комнаты прямо.
3. **На шлеме** открываем **Настройки → Bluetooth** и выбираем наш контроллер `ESP32 Gamepad`.
4. Заходим: **Библиотека → Неизвестные → vrPrototype**.
5. На правом контроллере нажимаем кнопку **B**, а на левом контроллере много раз нажимаем на **client**, пока не запустится мир.
6. Готово!

## Bluetooth

- **Контроллер выстрела (`ESP32 Gamepad`)** — обычный Bluetooth-геймпад, подключается в настройках Bluetooth шлема (или Windows, если игра запущена на ПК). Если контроллеров два — N1 и N2, они должны называться по-разному.
- **Телеметрия робота (`ELLIC Telemetry`)** — отдельное BLE-устройство. В настройках Bluetooth его искать не нужно: приложение само находит его при запуске. При первом запуске разрешите доступ к геолокации — без этого BLE-сканирование на Pico не работает.

## Разработка

- Движок: Unreal Engine 5.3.
- Основной код: `Source/vrPrototype/Public/EllicBluetoothManager.*`, `EllicTelemetryActor.*`, `EllicTelemetryTypes.h`, `EllicTelemetryStore.*`, `EllicGraphWidget.*`.
- Плагин UnrealOpenCode и MCP-сервер: `Plugins/UnrealOpenCode/`.
- Сборка Windows/Android и настройка OpenCode + MCP: [`Docs/DEPLOYMENT.md`](Docs/DEPLOYMENT.md).
- Короткая экскурсия по запуску: [`Docs/TOUR.md`](Docs/TOUR.md).

### Быстрая сборка

```powershell
# Редактор
Engine\Build\BatchFiles\Build.bat vrPrototypeEditor Win64 Development ^
  -Project="<путь>\vrPrototype.uproject" -WaitMutex -FromMsBuild

# Android APK
Engine\Build\BatchFiles\Build.bat vrPrototype Android Development ^
  -Project="<путь>\vrPrototype.uproject" -WaitMutex -FromMsBuild
```

APK после сборки: `Binaries/Android/vrPrototype-arm64.apk`.

## Структура

| Путь | Назначение |
|---|---|
| `Source/vrPrototype/` | C++-код BLE, парсер телеметрии, HUD/графики |
| `Plugins/UnrealOpenCode/` | редакторский плагин и MCP-сервер для OpenCode |
| `Plugins/ble-utilities-unreal-master/` | BLE-транспорт для Android/Windows |
| `Content/` | Blueprint-ы, карты, модели и ассеты |
| `Config/` | настройки проекта |
| `Docs/` | инструкции по запуску и развёртыванию |
| `Windows/`, `Android_ASTC/` | локальные результаты упаковки (не хранятся в git) |
