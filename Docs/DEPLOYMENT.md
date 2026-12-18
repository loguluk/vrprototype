# Инструкция по развёртыванию и подключению

Это инструкция для связки:

- **ПК**: Unreal Engine 5.3, проект `vrPrototype`, плагин `UnrealOpenCode`, MCP-сервер, OpenCode v2.6.4;
- **Pico 4**: APK проекта, BLE-телеметрия робота, BLE-геймпады-кнопки;
- **ESP32-кнопки N1 / N2**: `BleGamepad`, подключаются как Bluetooth HID-геймпады;
- **ESP32 робота**: телеметрия по BLE NUS (`ELLIC Telemetry`).

> Под «сервером» ниже понимается серверная часть **OpenCode + UnrealOpenCode MCP** на ПК. Отдельного dedicated game server в проекте сейчас нет: есть только `vrPrototype.Target.cs` и `vrPrototypeEditor.Target.cs`; для сетевой игры используется PIE / Listen Server.

---

## 1. Требования

| Компонент | Версия / примечание |
|---|---|
| Unreal Engine | 5.3 |
| Node.js | 20+ (проверено на 24.22) |
| OpenCode | 2.6.4 (desktop/CLI) |
| JDK для Android | JDK 17, `JAVA_HOME` должен указывать на существующий JDK |
| Android SDK / NDK | NDK 25.1, SDK 33 (как в проекте) |
| PlatformIO | для прошивки ESP32-кнопок |
| Pico 4 | Android 10; разрешение на геолокацию для BLE-сканирования |

На текущей машине OpenCode CLI лежит здесь:

```text
C:\Users\loguluk\AppData\Local\Programs\ai.opencode.desktop\opencode-cli.exe
```

Если `opencode` не в PATH — используйте полный путь к `opencode-cli.exe`.

---

## 2. Развёртывание сервера OpenCode + UnrealOpenCode

### 2.1. Сборка MCP-сервера

MCP-сервер — это Node.js-процесс, который OpenCode запускает через stdio.

```powershell
cd <ПРОЕКТ>\Plugins\UnrealOpenCode\Resources\MCPServer
npm install --allow-remote=all
npm run build
```

Почему `--allow-remote=all`: npm 12 блокирует загрузку tarball-ов с `EALLOWREMOTE`. Если у вас npm без этой политики — хватит обычного `npm install`.

Проверка:

```powershell
Test-Path .\dist\index.js   # должно быть True
```

`node_modules` и `dist` не хранятся в git (они в `.gitignore` плагина), поэтому после клона их нужно собрать заново.

### 2.2. Сборка редактора UE

```powershell
& "E:\G\gg\ggg\UE_5.3\Engine\Build\BatchFiles\Build.bat" `
  vrPrototypeEditor Win64 Development `
  -Project="<ПРОЕКТ>\vrPrototype.uproject" `
  -WaitMutex -FromMsBuild
```

Плагин `UnrealOpenCode` уже включён в `vrPrototype.uproject`:

```json
{ "Name": "UnrealOpenCode", "Enabled": true }
```

Если редактор уже открыт с Live Coding, сборка editor target завершится ошибкой `Unable to build while Live Coding is active` — закройте редактор и соберите снова.

### 2.3. Запуск редактора UE

```powershell
& "E:\G\gg\ggg\UE_5.3\Engine\Binaries\Win64\UnrealEditor.exe" `
  "<ПРОЕКТ>\vrPrototype.uproject"
```

В логе должны появиться строки:

```text
UnrealOpenCode Editor module loaded
TCP server started on port 3000
```

TCP-порт по умолчанию — `3000`. Проверить, что он слушается:

```powershell
Get-NetTCPConnection -LocalPort 3000 -State Listen
```

Если порт занят, плагин пробует 3001–3010; тогда нужно поменять `UEOC_PORT` в конфиге OpenCode или задать `TcpPort` в `Config/DefaultEngine.ini` в секции `[UnrealOpenCode]`.

### 2.4. Регистрация MCP-сервера в OpenCode v2.6.4

Для OpenCode v2.6.4 используется формат `mcp.servers` с `command`-массивом и `environment`. Проще всего добавить сервер командой:

```powershell
opencode mcp add unrealopencode --global `
  --env UEOC_HOST=localhost `
  --env UEOC_PORT=3000 `
  --env UEOC_PROJECT_ROOT=<ПРОЕКТ> `
  -- node <ПРОЕКТ>/Plugins/UnrealOpenCode/Resources/MCPServer/dist/index.js
```

Команда запишет запись в глобальный конфиг:

```text
C:\Users\loguluk\.config\opencode\opencode.json
```

Внутри должно получиться примерно так:

```json
{
  "mcp": {
    "servers": {
      "unrealopencode": {
        "type": "local",
        "command": [
          "node",
          "D:/unrealPROJECTS/MyPHone/vrPrototype/Plugins/UnrealOpenCode/Resources/MCPServer/dist/index.js"
        ],
        "environment": {
          "UEOC_HOST": "localhost",
          "UEOC_PORT": "3000",
          "UEOC_PROJECT_ROOT": "D:/unrealPROJECTS/MyPHone/vrPrototype"
        }
      }
    }
  }
}
```

Важно:

- используйте **абсолютные пути** в `command` и `UEOC_PROJECT_ROOT`;
- старый формат `mcp.<name>` + `"command": "node"` + `"args"` OpenCode v2.6.4 **игнорирует**;
- не создавайте одновременно project-level `opencode.json` с тем же именем сервера — в проверке это приводило к отключению MCP-неймспейса. Достаточно глобального конфига или одного project-level.

После правки конфига:

```powershell
opencode reload
opencode mcp list
```

Ожидаемый вывод:

```text
✓ solidcraft      connected
✓ unrealopencode  connected
```

### 2.5. Запуск OpenCode и проверка

Запустите OpenCode (desktop или CLI) из папки проекта:

```powershell
cd <ПРОЕКТ>
opencode
```

Проверка через MCP-инструменты OpenCode:

- `ping` → должен вернуть `pong: {"status":"ok"}`;
- `get_scene_hierarchy` → список акторов текущего уровня;
- `get_output_log` → записи лога UE;
- `get_asset_details` → информация об ассете.

Если редактор UE был запущен позже OpenCode — это нормально: MCP-сервер переподключается к UE по требованию при следующем вызове инструмента.

### 2.6. Ограничение Slate-панели

В редакторе есть панель `Window → UnrealOpenCode`, но она написана под старый HTTP API OpenCode (`localhost:4096`). OpenCode v2.6.4 поднимает сервис на случайном порту и использует другой OpenAPI, поэтому **панель чата может не подключаться**. MCP-инструменты при этом работают через OpenCode CLI/desktop. Для чата используйте OpenCode, а не встроенную панель.

---

## 3. Сборка и установка на Pico 4

```powershell
& "E:\G\gg\ggg\UE_5.3\Engine\Build\BatchFiles\Build.bat" `
  vrPrototype Android Development `
  -Project="<ПРОЕКТ>\vrPrototype.uproject" `
  -WaitMutex -FromMsBuild
```

APK:

```text
<ПРОЕКТ>\Binaries\Android\vrPrototype-arm64.apk
```

Установка на Pico:

```powershell
adb install -r "<ПРОЕКТ>\Binaries\Android\vrPrototype-arm64.apk"
```

Если Gradle пишет `JAVA_HOME is set to an invalid directory`, задайте:

```powershell
$env:JAVA_HOME = "C:\Program Files\Java\jdk-17"
```

Перед первым запуском на Pico/Android:

- разрешите приложению доступ к **геолокации** (`ACCESS_FINE_LOCATION`) — без него BLE-сканер не находит устройства;
- включите Bluetooth на Pico;
- для Android 12+ (если устройство новее Pico 4) понадобятся `BLUETOOTH_SCAN` / `BLUETOOTH_CONNECT`; в текущем манифесте их нет.

---

## 4. ESP32-кнопки N1 и N2 (BLE Gamepad)

Исходник:

```text
C:\Users\loguluk\Documents\PlatformIO\Projects\esp-32-button\src\main.cpp
```

Проект PlatformIO:

```text
esp-32-button/
  platformio.ini
  src/main.cpp
```

`main.cpp` использует библиотеку `ESP32-BLE-Gamepad` (`BleGamepad`), кнопка на пине `14`, дребезг 30 мс, одно нажатие = `BUTTON_1`.

### 4.1. Имена устройств N1 / N2

В коде сейчас:

```cpp
BleGamepad bleGamepad("ESP32 Gamepad N2", "lemmingDev", 100);
```

Именно эта строка задаёт имя, которое видно в Bluetooth. Для второй платы поменяйте имя на `N1`:

```cpp
BleGamepad bleGamepad("ESP32 Gamepad N1", "lemmingDev", 100);
```

Если обе платы прошиты как `N2`, в списке Bluetooth будут два одинаковых `ESP32 Gamepad N2` — их нельзя будет отличить. Прошейте N1 с именем `N1`, N2 — с именем `N2`.

### 4.2. Прошивка через PlatformIO

Из папки проекта `esp-32-button`:

```powershell
pio run                 # собрать
pio run -t upload       # прошить подключённую плату
pio device monitor -b 115200
```

Либо в VS Code: PlatformIO → Build / Upload / Monitor. Порт платы можно посмотреть командой `pio device list`.

В мониторе после старта ожидается:

```text
Ожидание подключения по Bluetooth...
```

Пока геймпад ни к чему не подключён, `bleGamepad.isConnected()` возвращает `false`, и `loop()` ничего не делает — это нормально.

### 4.3. Важно по кнопке

В коде:

```cpp
pinMode(BUTTON_PIN, INPUT);   // без подтяжек!
#define PRESSED_LEVEL LOW
```

`INPUT` без подтяжки означает, что в отпущенном состоянии пин 14 «висит» в воздухе, если на плате нет внешнего резистора к 3.3 В. Это может давать ложные срабатывания.

Если внешней подтяжки нет — замените на:

```cpp
pinMode(BUTTON_PIN, INPUT_PULLUP);
```

при условии, что кнопка замыкает пин на GND (как и предполагает `PRESSED_LEVEL LOW`). Если кнопка, наоборот, замыкает на 3.3 В — используйте внешний pull-down и `PRESSED_LEVEL HIGH`.

### 4.4. Подключение к Windows (PC VR)

1. Прошейте плату N1 с именем `ESP32 Gamepad N1`, плату N2 — с именем `ESP32 Gamepad N2`.
2. Подайте питание. Устройство должно рекламироваться по BLE.
3. Windows: **Параметры → Bluetooth и устройства → Добавить устройство → Bluetooth**.
4. Выберите `ESP32 Gamepad N1` (и отдельно `ESP32 Gamepad N2`).
5. Проверьте: `Win+R` → `joy.cpl` → **Свойства** устройства → нажимайте кнопку; должен загораться `Button 1`.

Особенности:

- `BleGamepad` подключается только к одному центральному устройству. Если кнопка уже подключена к Pico, на Windows она не появится; сначала отключите/забудьте устройство на Pico.
- После перезагрузки ESP реклама возобновляется; иногда нужно заново выбрать устройство в Bluetooth.
- Windows может показать устройство как «HID-совместимый игровой контроллер» или «Gamepad»; это нормально.

### 4.5. Подключение к Pico 4

1. Убедитесь, что геймпад не подключён к ПК (выключите Bluetooth на ПК или «забудьте» устройство).
2. На Pico: **Настройки → Bluetooth → Подключить новое устройство**.
3. Выберите `ESP32 Gamepad N1` / `ESP32 Gamepad N2`.
4. Проверьте кнопку в игре или в тестовом приложении ввода.

Если Pico не видит устройство:

- проверьте, что ESP32 действительно рекламируется (перезагрузите плату, посмотрите Serial Monitor);
- проверьте, что не подключено к другому центральному устройству;
- проверьте батарею/питание платы.

### 4.6. Две кнопки N1/N2: важное ограничение

Обе платы в текущем коде отправляют **один и тот же `BUTTON_1`**. Для Windows/Pico это два разных HID-геймпада, но Unreal по умолчанию может:

- объединять ввод нескольких геймпадов на одного игрока;
- либо назначать их разным игрокам (зависит от PlayerController/GameViewport).

Если N1 и N2 должны выполнять **разные действия** у одного игрока, одного `BUTTON_1` недостаточно. Варианты:

1. **Одна плата с двумя кнопками**: добавить второй пин, `cfg.setButtonCount(2)`, для второй кнопки использовать `BUTTON_2` — UE сможет различить `Button 1` и `Button 2`.
2. **Разные кнопки на разных платах**: N1 отправляет `BUTTON_1`, N2 — `BUTTON_2`; но это поможет только если UE видит оба устройства как один геймпад или вы настроите ввод по индексу устройства.
3. **Разные игроки**: если N1 и N2 — для разных игроков, настройте назначение геймпадов игрокам (Gamepad 1 → Player 0, Gamepad 2 → Player 1) и проверьте на конкретной платформе (Windows VR / Pico).

Рекомендуемый и самый предсказуемый вариант для одного игрока — **одна ESP32 с двумя кнопками**.

---

## 5. BLE-телеметрия робота (ESP32 ELLIC)

Это отдельное BLE-устройство, не путать с кнопками-геймпадами.

- Имя устройства: `ELLIC Telemetry`.
- Сервис: Nordic UART Service `6e400001-b5a3-f393-e0a9-e50e24dcca9e`.
- TX (notify): `6e400003-b5a3-f393-e0a9-e50e24dcca9e`.
- Протокол: строки `M/L/R/E/D/C` с `\n`, версия v3.3.

На Pico:

1. Запустите `vrPrototype`.
2. Разрешите доступ к геолокации.
3. В логе/статусе BLE должны появиться:
   ```text
   Scanning
   Found: ELLIC Telemetry
   Connected
   Telemetry subscribed
   ```
4. Проверка приёма:
   - `GetPacketCount()` — число полных пакетов;
   - `GetPartialPacketCount()` — число неполных;
   - `GetBadLineCount()` — число битых строк;
   - `GetTelemetryDebugString()` — полная диагностика `chunks/bytes/lines/bad/pkt/last`.
5. Для вывода в кабину используйте `OnCleanTelemetryStringReceived` / `GetCleanText()` / `GetCleanTelemetry()`, а не `OnTelemetryRawReceived`: raw приходит кусками BLE и будет «прыгать».

Если `bad` растёт, а `pkt=0`: BLE теряет/склеивает чанки. В прошивке нужно увеличить `BLE_CHUNK_GAP_MS`, уменьшить `BLE_CHUNK_SIZE` или увеличить очередь; в UE есть только эвристический ресинк строк.

---

## 6. Быстрый чеклист

- [ ] `Plugins/UnrealOpenCode/Resources/MCPServer/dist/index.js` существует
- [ ] `opencode mcp list` показывает `unrealopencode connected`
- [ ] редактор `vrPrototype` запущен, порт 3000 слушается
- [ ] `ping` через OpenCode возвращает `pong: {"status":"ok"}`
- [ ] APK установлен на Pico, разрешение на геолокацию выдано
- [ ] телеметрия: `pkt > 0`, `bad` не растёт
- [ ] N1/N2 прошиты с разными именами и видны в Bluetooth
- [ ] кнопки проверены в `joy.cpl` / на Pico
- [ ] при необходимости исправлена подтяжка пина 14 (`INPUT_PULLUP` или внешний резистор)

---

## 7. Частые проблемы

| Симптом | Причина / решение |
|---|---|
| `opencode mcp list` не показывает `unrealopencode` | Конфиг в старом формате; используйте `mcp.servers` и `opencode mcp add` |
| `UE not connected` | Редактор `vrPrototype` не запущен или порт 3000 занят; откройте редактор или проверьте порт |
| `JAVA_HOME is set to an invalid directory` | Укажите валидный JDK 17 в `JAVA_HOME` |
| Slate-панель не отвечает | Она несовместима с OpenCode v2.6.4; используйте MCP через OpenCode |
| Pico не видит BLE-телеметрию | Не выдано разрешение на геолокацию / не запущен `vrPrototype` / порт занят |
| Кнопка срабатывает сама | Пин 14 без подтяжки; добавьте `INPUT_PULLUP` или внешний резистор |
| Две кнопки делают одно и то же | Обе платы шлют `BUTTON_1`; используйте одну плату с двумя кнопками или настройте разных игроков |
