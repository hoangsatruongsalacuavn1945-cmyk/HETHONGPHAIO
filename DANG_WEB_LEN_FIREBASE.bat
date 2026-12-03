@echo off
chcp 65001 >nul
cd /d "%~dp0"
title CHEMSTATION AI v5.0 - DANG TAI WEBSITE LEN GOOGLE FIREBASE HOSTING
echo =======================================================================
echo    DANG TAI HE THONG QUAN TRAC USV LEN GOOGLE FIREBASE CLOUD
echo    Du an: USV-Aqua-Sentinel
echo =======================================================================
echo.

echo [1/3] Kiem tra thu muc nguon chuan Single Source of Truth (public\)...
if not exist public\index.html (
    echo [LOI] Khong tim thay public\index.html!
    pause
    exit /b 1
)

echo.
echo [2/3] Dang kiem tra dang nhap Google...
call firebase login
if %errorlevel% neq 0 (
    echo [LOI] Dang nhap Firebase that bai (ma loi %errorlevel%).
    pause
    exit /b %errorlevel%
)

echo.
echo [3/3] Dang tai website len Google Hosting...
call firebase deploy --only hosting
if %errorlevel% neq 0 (
    echo [LOI] Firebase deploy that bai (ma loi %errorlevel%).
    pause
    exit /b %errorlevel%
)

echo.
echo =======================================================================
echo  [THANH CONG] Website da duoc cap nhat len Google Cloud thanh cong!
echo.
echo  Link Dashboard tong quan:
echo  https://usv-aqua-sentinel.web.app
echo.
echo  Link Ban do Ve tinh Google Maps:
echo  https://usv-aqua-sentinel.web.app/map
echo.
echo  Link Mo phong 3D WebGL:
echo  https://usv-aqua-sentinel.web.app/3d
echo =======================================================================
pause
