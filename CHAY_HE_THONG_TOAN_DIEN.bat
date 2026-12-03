@echo off
chcp 65001 >nul
cd /d "%~dp0"
title CHEMSTATION AI v5.0 - KHOI DONG HE THONG QUAN TRAC THUY VAN USV - AQUA SENTINEL 4G & LORA

echo =======================================================================
echo    HE THONG QUAN TRAC THUY VAN TU HANH USV BUOY - CHEMSTATION AI
echo    (KET NOI DUAL-LINK: 4G LTE VIETTEL & LORA LONG-RANGE TRAM BO GCS)
echo =======================================================================
echo.

echo [1/3] Dang kiem tra moi truong Python va Serial...
python --version >nul 2>&1
if %errorlevel% neq 0 (
    echo [LOI] Khong tim thay Python tren he thong. Vui long cai dat Python 3.10+.
    pause
    exit /b 1
)

echo [2/3] Dang mo Giao Dien Dashboard Aqua-Sentinel tren trinh duyet...
start "" cmd /c "timeout /t 2 /nobreak >nul && start http://localhost:8080/sentinel"

echo.
echo =======================================================================
echo  [OK] HE THONG DANG CHAY TRONG CUA SO NAY!
echo  - Dashboard Aqua-Sentinel HUD:  http://localhost:8080/sentinel
echo  - Ban Do 3D WebGL Truc Quan:    http://localhost:8080/3d
echo  - Dashboard Mobile Cloud:       http://localhost:8080/cloud
echo  - Co So Du Lieu Google Sheets: https://docs.google.com/spreadsheets/d/188ibulljtyfxsrM7BwbESRmD0rsrUSVqY60F3cL4FII
echo =======================================================================
echo  (Nhan Ctrl+C de dung Tram Bo GCS Web Server khi ket thuc phien lam viec)
echo.

echo [3/3] Dang khoi dong Tram Bo GCS Web Server (Foreground)...
python gcs_web_server.py --no-browser
if %errorlevel% neq 0 (
    echo [LOI] GCS Web Server dung voi ma loi %errorlevel%.
    pause
)
