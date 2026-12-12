@echo off
chcp 437 >nul
rem ===========================================================
rem  Start a user-mode Mosquitto broker for the door demo.
rem  (No admin needed. Close this window to stop the broker.)
rem ===========================================================
set "MQ=C:\Program Files\mosquitto\mosquitto.exe"
set "CONF=%~dp0mosquitto_door.conf"

if not exist "%MQ%" (
    echo [ERROR] mosquitto.exe not found
    pause
    exit /b 1
)

echo Starting broker: listener 0.0.0.0:1883  (anonymous OK)
echo Keep this window open. Press Ctrl+C to stop.
echo.
"%MQ%" -c "%CONF%"
