@echo off
rem Starts the breadboard page server in its own window and opens the page.
rem Double-click this file. Keep the window open while you use the page.
title Breadboard server
cd /d "%~dp0.."
start "" http://localhost:4310
"%USERPROFILE%\.platformio\penv\Scripts\python.exe" tools\breadboard_server.py 4310
pause
