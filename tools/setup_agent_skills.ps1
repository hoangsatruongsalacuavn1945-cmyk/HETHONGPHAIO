<#
.SYNOPSIS
    Syncs curated ChemStation AI project skills from the local cold archive into .agents\skills\
    and provides on-demand search/add/remove without bloating system prompts.
#>
[CmdletBinding()]
param(
    [string]$Search,
    [string]$Add,
    [string]$Remove,
    [switch]$Status
)

$ErrorActionPreference = 'Stop'

$RepoRoot = Split-Path -Parent $PSScriptRoot
$WorkspaceSkillsDir = Join-Path $RepoRoot ".agents\skills"
$ArchiveDir = Join-Path $env:USERPROFILE ".agents\skills-archive"
$GlobalConfigSkillsDir = Join-Path $env:USERPROFILE ".gemini\config\skills"
$GlobalAgentsSkillsDir = Join-Path $env:USERPROFILE ".agents\skills"

$ProjectSkills = @(
    "cpp-pro",
    "c-pro",
    "firmware-analyst",
    "python-pro",
    "javascript-pro",
    "threejs-skills",
    "3d-web-experience",
    "frontend-design",
    "progressive-web-app",
    "firebase",
    "google-sheets-automation",
    "xlsx-official"
)

function Get-DirCount([string]$Path) {
    if (Test-Path $Path) {
        return (Get-ChildItem -Path $Path -Directory).Count
    }
    return 0
}

function Remove-DirForce([string]$TargetDir) {
    if (-not (Test-Path $TargetDir)) { return }
    # Clear ReadOnly attributes recursively so Windows never blocks cleanup
    Get-ChildItem -Path $TargetDir -Recurse -Force -ErrorAction SilentlyContinue | ForEach-Object {
        if ($_.Attributes -band [System.IO.FileAttributes]::ReadOnly) {
            $_.Attributes = $_.Attributes -bxor [System.IO.FileAttributes]::ReadOnly
        }
    }
    $item = Get-Item -Path $TargetDir -Force
    if ($item.Attributes -band [System.IO.FileAttributes]::ReadOnly) {
        $item.Attributes = $item.Attributes -bxor [System.IO.FileAttributes]::ReadOnly
    }
    Remove-Item -Path $TargetDir -Recurse -Force
}

if ($Search) {
    if (-not (Test-Path $ArchiveDir)) {
        Write-Error "Archive directory not found: $ArchiveDir"
    }
    $matches = Get-ChildItem -Path $ArchiveDir -Directory |
        Where-Object { $_.Name -like "*$Search*" } |
        Select-Object -ExpandProperty Name |
        Sort-Object
    if ($matches.Count -eq 0) {
        Write-Host "No skills matching '$Search' found in archive."
    } else {
        Write-Host "Found $($matches.Count) skill(s) matching '$Search':"
        $matches | ForEach-Object { Write-Host "  - $_" }
    }
    exit 0
}

if ($Add) {
    if (-not (Test-Path $ArchiveDir)) {
        Write-Error "Archive directory not found: $ArchiveDir"
    }
    $src = Join-Path $ArchiveDir $Add
    if (-not (Test-Path $src)) {
        Write-Error "Skill '$Add' not found in archive: $ArchiveDir"
    }
    New-Item -ItemType Directory -Path $WorkspaceSkillsDir -Force | Out-Null
    $dest = Join-Path $WorkspaceSkillsDir $Add
    Remove-DirForce $dest
    Copy-Item -Path $src -Destination $dest -Recurse -Force
    Write-Host "Added '$Add' to $WorkspaceSkillsDir"
    exit 0
}

if ($Remove) {
    $target = Join-Path $WorkspaceSkillsDir $Remove
    if (Test-Path $target) {
        Remove-DirForce $target
        Write-Host "Removed '$Remove' from $WorkspaceSkillsDir"
    } else {
        Write-Host "Skill '$Remove' is not installed in $WorkspaceSkillsDir"
    }
    exit 0
}

if ($Status) {
    Write-Host "Global config skills : $(Get-DirCount $GlobalConfigSkillsDir) ($GlobalConfigSkillsDir)"
    Write-Host "Global .agents skills: $(Get-DirCount $GlobalAgentsSkillsDir) ($GlobalAgentsSkillsDir)"
    Write-Host "Workspace skills     : $(Get-DirCount $WorkspaceSkillsDir) ($WorkspaceSkillsDir)"
    Write-Host "Archive skills       : $(Get-DirCount $ArchiveDir) ($ArchiveDir)"
    if (Test-Path $WorkspaceSkillsDir) {
        $wsNames = (Get-ChildItem -Path $WorkspaceSkillsDir -Directory | Sort-Object Name).Name -join ", "
        Write-Host "Active workspace     : $wsNames"
    }
    exit 0
}

# Default action: sync the 12 curated project skills
if (-not (Test-Path $ArchiveDir)) {
    Write-Error "Archive directory not found: $ArchiveDir"
}

New-Item -ItemType Directory -Path $WorkspaceSkillsDir -Force | Out-Null
# Clear ReadOnly on .agents and .agents\skills if set
foreach ($p in @((Split-Path -Parent $WorkspaceSkillsDir), $WorkspaceSkillsDir)) {
    if (Test-Path $p) {
        $it = Get-Item -Path $p -Force
        if ($it.Attributes -band [System.IO.FileAttributes]::ReadOnly) {
            $it.Attributes = $it.Attributes -bxor [System.IO.FileAttributes]::ReadOnly
        }
    }
}

# Archive any unlisted skill missing from archive before removing from workspace
Get-ChildItem -Path $WorkspaceSkillsDir -Directory | ForEach-Object {
    if ($ProjectSkills -notcontains $_.Name) {
        $archDest = Join-Path $ArchiveDir $_.Name
        if (-not (Test-Path $archDest)) {
            Copy-Item -Path $_.FullName -Destination $archDest -Recurse -Force
        }
        Remove-DirForce $_.FullName
    }
}

$synced = 0
foreach ($skill in $ProjectSkills) {
    $src = Join-Path $ArchiveDir $skill
    if (-not (Test-Path (Join-Path $src "SKILL.md"))) {
        Write-Error "Missing SKILL.md for '$skill' in $ArchiveDir"
    }
    $dest = Join-Path $WorkspaceSkillsDir $skill
    Remove-DirForce $dest
    Copy-Item -Path $src -Destination $dest -Recurse -Force
    $synced++
}

Write-Host "Synced $synced project skills into $WorkspaceSkillsDir"
