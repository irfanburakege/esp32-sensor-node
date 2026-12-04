@echo off
rem Double-click to start an MQTT development session (broker on, port 1883 open).
powershell -ExecutionPolicy Bypass -File "%~dp0mqtt_dev.ps1" on
pause
