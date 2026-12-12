@echo off
chcp 65001 >nul
cd /d "%~dp0"
title CHEMSTATION AI - CAP NHAT & DONG BO TOAN HE THONG
echo =======================================================================
echo   CAP NHAT TU DONG TOAN HE THONG (WEB + CLOUD + ESP32 TRAM BO + PHAO S3)
echo =======================================================================
python tools\auto_sync_and_update.py
if %errorlevel% neq 0 (
    echo [LOI] Qua trinh cap nhat gap su co (ma %errorlevel%).
    pause
    exit /b %errorlevel%
)
echo.
echo [THANH CONG] Da cap nhat va dong bo xong toan bo he thong!
pause
