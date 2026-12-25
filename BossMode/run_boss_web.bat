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
echo Запуск локального сервера «ELLIC. Босс против зала»...
echo Экран зала откроется в браузере. Окно сервера не закрывайте.
python server.py --port 8080 --open-browser %*
if errorlevel 1 pause
