@echo off
chcp 65001 >nul
cd /d "%~dp0"
title CHEMSTATION AI v5.0 - TOOL NAP FIRMWARE TU DONG
color 0B
echo ========================================================
echo     CHEMSTATION AI — TOOL NẠP FIRMWARE PHẦN CỨNG THẬT
echo     Hỗ trợ: Phao USV (ESP32-S3) & Trạm Bờ GCS (ESP32)
echo ========================================================
echo.
python "%~dp0nap_code.py"
echo.
pause
