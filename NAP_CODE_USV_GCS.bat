@echo off
chcp 65001 >nul
cd /d "%~dp0"
title CHEMSTATION AI v5.2-PRO - TOOL NAP FIRMWARE TU DONG
color 0B
echo ========================================================
echo     CHEMSTATION AI — TOOL NAP FIRMWARE PHAN CUNG THAT
echo     Ho tro: Phao USV (ESP32-S3), GCS (ESP32), ESP32-CAM
echo ========================================================
echo.
if not "%~1"=="" (
    python "%~dp0nap_code.py" %*
    goto :done
)
echo   [1] Che do tuong tac (Chon 1 mach + Serial Monitor)
echo   [2] Tu dong quet va nap TAT CA mach dang cam (--all)
echo.
set /p "MODE=Chon che do [1/2, mac dinh 1]: "
if "%MODE%"=="2" (
    python "%~dp0nap_code.py" --all
) else (
    python "%~dp0nap_code.py"
)
:done
echo.
pause
