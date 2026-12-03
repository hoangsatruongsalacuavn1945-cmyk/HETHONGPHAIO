@echo off
chcp 65001 >nul
cd /d "%~dp0"
title CHEMSTATION AI v5.0 - GCS WEB DASHBOARD & BAN DO 3D
echo ====================================================================
echo   KHOI DONG TRAM DIEU KHIEN GCS WEB DASHBOARD & BAN DO 3D
echo ====================================================================
echo.
echo [*] Dang khoi dong Web Server cuc bo tai http://localhost:8080 ...
echo [*] Tu dong do tim cong USB Serial cua Tram Bo GCS...
echo.
python gcs_web_server.py
if %errorlevel% neq 0 (
    echo [LOI] gcs_web_server.py thoat voi ma loi %errorlevel%.
)
pause
