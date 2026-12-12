# ChemStation AI Dedicated Cloud / LAN Ingestion Server Launcher (Windows PowerShell)
$ErrorActionPreference = "Stop"
$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
Set-Location $Root

$LanIp = (Get-NetIPAddress -AddressFamily IPv4 -ErrorAction SilentlyContinue |
  Where-Object { $_.IPAddress -notlike "127.*" -and $_.IPAddress -notlike "169.254.*" -and $_.PrefixOrigin -ne "WellKnown" } |
  Select-Object -First 1 -ExpandProperty IPAddress)
if (-not $LanIp) { $LanIp = "127.0.0.1" }

Write-Host "=================================================================" -ForegroundColor Cyan
Write-Host " USV CHEMSTATION AI - DEDICATED TELEMETRY & CAMERA CLOUD SERVER " -ForegroundColor Green
Write-Host "=================================================================" -ForegroundColor Cyan
Write-Host " Dashboard Web    : http://${LanIp}:8080/"
Write-Host " LCD Mirror       : http://${LanIp}:8080/lcd"
Write-Host " 3D LiDAR & Water : http://${LanIp}:8080/lidar3d"
Write-Host " Telemetry Ingest : http://${LanIp}:8080/api/ingest" -ForegroundColor Yellow
Write-Host " Camera Upload    : http://${LanIp}:8080/api/cam_upload" -ForegroundColor Yellow
Write-Host ""
Write-Host " [Serial Config cho ESP32 GCS]  SRV_URL:http://${LanIp}:8080/api/ingest"
Write-Host " [Serial Config cho ESP32-CAM]  SRV_URL:http://${LanIp}:8080/api/cam_upload"
Write-Host "=================================================================" -ForegroundColor Cyan

$env:GCS_BIND_HOST = "0.0.0.0"
python "$Root\gcs_web_server.py"
