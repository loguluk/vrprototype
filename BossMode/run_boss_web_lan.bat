@echo off
chcp 65001 >nul
setlocal
cd /d "%~dp0"
where python >nul 2>nul
if errorlevel 1 (
  echo Python 3 не найден. Установите Python 3.10+ и повторите запуск.
  pause
  exit /b 1
)
echo Запуск сервера для второго экрана зала (панель оператора разрешена из локальной сети).
echo Используйте только в доверенной сети арены!
python server.py --port 8080 --open-browser --allow-remote-op %*
if errorlevel 1 pause
