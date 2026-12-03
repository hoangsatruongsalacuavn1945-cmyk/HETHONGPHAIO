@echo off
chcp 65001 >nul
cd /d "%~dp0"
title CHEMSTATION AI v5.0 - TEST MODEL 0-TOKEN
echo ====================================================================
echo   KIEM TRA VA DUNG THU AI LOCAL (0-TOKEN, MIEN PHI 100%%)
echo ====================================================================
echo.
python ai_client.py
echo.
pause
