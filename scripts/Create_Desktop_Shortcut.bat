@echo off
setlocal
title Earshot - Create Desktop Shortcut

powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0create_shortcut.ps1"
if %ERRORLEVEL% neq 0 (
    echo.
    echo Shortcut creation failed with exit code %ERRORLEVEL%.
)

echo.
pause
endlocal
