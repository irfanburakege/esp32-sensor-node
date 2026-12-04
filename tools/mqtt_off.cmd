@echo off
rem Double-click when you're done (port 1883 closed, broker stopped).
powershell -ExecutionPolicy Bypass -File "%~dp0mqtt_dev.ps1" off
pause
