@echo off
chcp 437 >nul
setlocal

rem ===========================================================
rem  Configure Mosquitto for LAN access (CX-ESP32S3 door demo)
rem  Double-click this file, click "Yes" on the UAC prompt.
rem  Keep the window open until it says "DONE".
rem ===========================================================

net session >nul 2>&1
if %errorlevel% neq 0 (
    echo Requesting administrator rights...
    powershell -NoProfile -Command "Start-Process -FilePath '%~f0' -Verb RunAs"
    exit /b
)

echo ============================================
echo  Step 1/4  backup mosquitto.conf
echo ============================================
set "CONF=C:\Program Files\mosquitto\mosquitto.conf"
if not exist "%CONF%" (
    echo [ERROR] %CONF% not found. Is Mosquitto installed?
    pause
    exit /b 1
)
if not exist "%CONF%.bak" copy /y "%CONF%" "%CONF%.bak" >nul

echo ============================================
echo  Step 2/4  write new config
echo ============================================
> "%CONF%" echo # CX-ESP32S3 door demo config
>>"%CONF%" echo listener 1883 0.0.0.0
>>"%CONF%" echo allow_anonymous true
>>"%CONF%" echo persistence false
>>"%CONF%" echo log_dest file C:\Program Files\mosquitto\mosquitto.log

echo ============================================
echo  Step 3/4  restart mosquitto service
echo ============================================
net stop mosquitto >nul 2>&1
net start mosquitto >nul 2>&1
timeout /t 3 >nul

echo ============================================
echo  Step 4/4  open firewall TCP 1883
echo ============================================
netsh advfirewall firewall delete rule name="mosquitto-door-1883" >nul 2>&1
netsh advfirewall firewall add rule name="mosquitto-door-1883" dir=in action=allow protocol=TCP localport=1883 profile=any

echo.
echo ---------- listening check ----------
netstat -ano | findstr ":1883"
echo.
echo If you see 0.0.0.0:1883 above  ->  SUCCESS
echo If you only see 127.0.0.1     ->  FAILED, config not applied
echo.
echo DONE.
pause
