<#
.SYNOPSIS
    Launch GCS Web Server in LAN mode and optional Cloudflare Quick Tunnel for mobile access.
.EXAMPLE
    .\start_mobile_tunnel.ps1
    .\start_mobile_tunnel.ps1 -Port 8080 -Tunnel
#>
param(
    [ValidateRange(1, 65535)]
    [int]$Port = 8080,
    [switch]$Tunnel,
    [string]$ComPort = ""
)

$ErrorActionPreference = "Stop"
$RepoRoot = $PSScriptRoot
Set-Location $RepoRoot

function Get-LanIPv4Addresses {
    $ips = @()
    try {
        $ips = Get-NetIPAddress -AddressFamily IPv4 -ErrorAction Stop |
            Where-Object {
                $_.IPAddress -and
                $_.IPAddress -ne "127.0.0.1" -and
                -not $_.IPAddress.StartsWith("169.254.") -and
                $_.AddressState -eq "Preferred"
            } |
            Select-Object -ExpandProperty IPAddress -Unique
    } catch {
        $ips = @()
    }
    if (-not $ips -or $ips.Count -eq 0) {
        try {
            $ips = [System.Net.Dns]::GetHostAddresses([System.Net.Dns]::GetHostName()) |
                Where-Object {
                    $_.AddressFamily -eq [System.Net.Sockets.AddressFamily]::InterNetwork -and
                    -not $_.IPAddressToString.StartsWith("127.") -and
                    -not $_.IPAddressToString.StartsWith("169.254.")
                } |
                ForEach-Object { $_.IPAddressToString } |
                Select-Object -Unique
        } catch {
            $ips = @()
        }
    }
    return @($ips)
}

$PythonExe = Join-Path $RepoRoot ".venv\Scripts\python.exe"
if (-not (Test-Path $PythonExe)) {
    $pyCmd = Get-Command python -ErrorAction SilentlyContinue
    if ($pyCmd) {
        $PythonExe = $pyCmd.Source
    } else {
        Write-Error "Python executable not found in .venv or PATH."
        exit 1
    }
}

$ServerScript = Join-Path $RepoRoot "gcs_web_server.py"
$ServerArgs = @($ServerScript, "$Port", "--lan", "--no-browser")
if ($ComPort -and $ComPort.Trim() -ne "") {
    $ServerArgs += $ComPort.Trim()
}

$LanIPs = Get-LanIPv4Addresses

Write-Host ""
Write-Host "=================================================================" -ForegroundColor Cyan
Write-Host "  USV AQUA SENTINEL - MOBILE LAN & TUNNEL LAUNCHER" -ForegroundColor Cyan
Write-Host "=================================================================" -ForegroundColor Cyan
Write-Host "  Localhost : http://127.0.0.1:$Port/mobile  (or /app)"
if ($LanIPs.Count -gt 0) {
    foreach ($ip in $LanIPs) {
        Write-Host "  LAN Phone : http://${ip}:$Port/mobile" -ForegroundColor Green
        Write-Host "  LAN App   : http://${ip}:$Port/app" -ForegroundColor Green
    }
} else {
    Write-Host "  LAN Phone : (No non-loopback IPv4 adapter detected)" -ForegroundColor Yellow
}

$CloudflaredCmd = Get-Command cloudflared -ErrorAction SilentlyContinue
$UseTunnel = ($null -ne $CloudflaredCmd)

if ($Tunnel -and -not $UseTunnel) {
    Write-Host ""
    Write-Host "  [!] -Tunnel requested, but 'cloudflared' was not found in PATH." -ForegroundColor Yellow
    Write-Host "      Install via: winget install Cloudflare.cloudflared" -ForegroundColor Yellow
    Write-Host "      Continuing in LAN-only mode..." -ForegroundColor Yellow
}

if ($UseTunnel) {
    $LogDir = Join-Path $RepoRoot "logs"
    if (-not (Test-Path $LogDir)) {
        New-Item -ItemType Directory -Path $LogDir -Force | Out-Null
    }
    $CfOutLog = Join-Path $LogDir "cloudflared_stdout.log"
    $CfErrLog = Join-Path $LogDir "cloudflared_stderr.log"
    if (Test-Path $CfOutLog) { Remove-Item $CfOutLog -Force -ErrorAction SilentlyContinue }
    if (Test-Path $CfErrLog) { Remove-Item $CfErrLog -Force -ErrorAction SilentlyContinue }

    Write-Host "  Cloudflare: Spawning tunnel -> http://127.0.0.1:$Port ..." -ForegroundColor Magenta
    Write-Host "=================================================================" -ForegroundColor Cyan
    Write-Host ""

    $ServerProc = $null
    $CfProc = $null
    try {
        $ServerProc = Start-Process -FilePath $PythonExe -ArgumentList $ServerArgs -WorkingDirectory $RepoRoot -NoNewWindow -PassThru
        $CfProc = Start-Process -FilePath $CloudflaredCmd.Source `
            -ArgumentList @("tunnel", "--url", "http://127.0.0.1:$Port") `
            -WorkingDirectory $RepoRoot `
            -RedirectStandardOutput $CfOutLog `
            -RedirectStandardError $CfErrLog `
            -NoNewWindow -PassThru

        $TunnelUrl = $null
        $Deadline = (Get-Date).AddSeconds(25)
        while ((Get-Date) -lt $Deadline -and -not $TunnelUrl) {
            if ($CfProc.HasExited) { break }
            foreach ($logFile in @($CfErrLog, $CfOutLog)) {
                if (Test-Path $logFile) {
                    $raw = Get-Content $logFile -Raw -ErrorAction SilentlyContinue
                    if ($raw -match 'https://[a-zA-Z0-9-]+\.trycloudflare\.com') {
                        $TunnelUrl = $Matches[0]
                        break
                    }
                }
            }
            if (-not $TunnelUrl) {
                Start-Sleep -Milliseconds 400
            }
        }

        if ($TunnelUrl) {
            Write-Host ""
            Write-Host "  [4G/PUBLIC HTTPS TUNNEL READY]" -ForegroundColor Green
            Write-Host "  Mobile URL : $TunnelUrl/mobile" -ForegroundColor Green
            Write-Host "  App URL    : $TunnelUrl/app" -ForegroundColor Green
            Write-Host ""
        } else {
            Write-Host "  [!] Cloudflare tunnel URL not detected yet; check logs\cloudflared_stderr.log" -ForegroundColor Yellow
        }

        Wait-Process -Id $ServerProc.Id
    } finally {
        if ($CfProc -and -not $CfProc.HasExited) {
            Stop-Process -Id $CfProc.Id -Force -ErrorAction SilentlyContinue
        }
        if ($ServerProc -and -not $ServerProc.HasExited) {
            Stop-Process -Id $ServerProc.Id -Force -ErrorAction SilentlyContinue
        }
    }
} else {
    Write-Host "=================================================================" -ForegroundColor Cyan
    Write-Host ""
    & $PythonExe @ServerArgs
}
