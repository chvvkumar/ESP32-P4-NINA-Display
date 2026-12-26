# build_firmware.ps1
# Compiles the ESP32-P4 NINA Display project with ESP-IDF 5.5.2
# and generates factory + OTA firmware binaries in the firmware/ folder.
#
# Usage:
#   .\build_firmware.ps1              # Normal build
#   .\build_firmware.ps1 -FullClean   # Clean rebuild
#   .\build_firmware.ps1 -Family round # Build the round-family binary (build_round/)
#   .\build_firmware.ps1 -Family square # Explicit square build (the default)
#   .\build_firmware.ps1 -Family landscape # Build the landscape-family binary (build_landscape/)
#   .\build_firmware.ps1 -OTA         # Build + OTA flash to both devices
#   .\build_firmware.ps1 -OTA -Devices "NinaDash1.lan","NinaDash2.lan"
#   .\build_firmware.ps1 -Release      # Enforce clean tree + tag matches version.txt, fail otherwise

[Diagnostics.CodeAnalysis.SuppressMessageAttribute('PSAvoidUsingPlainTextForPassword', 'Password',
    Justification='Dev tool: password sourced from env var or interactive prompt; not persisted.')]
param(
    [string]$IdfPath = "C:\Espressif\frameworks\esp-idf-v5.5.2",
    [ValidateSet("square", "round", "landscape")]
    [string]$Family = "square",
    [switch]$FullClean,
    [switch]$OTA,
    [switch]$Release,
    [string[]]$Devices = @("NinaDash2.lan"),
    [string]$Password = $(if ($env:NINADASH_PASSWORD) { $env:NINADASH_PASSWORD } else { "changeme123!" })
)

$ErrorActionPreference = "Stop"

# Interactive menu when invoked without arguments
if ($PSBoundParameters.Count -eq 0) {
    function Show-Menu {
        param($IdfPath, $FullClean, $OTA, $Devices, $Family)
        Write-Host ""
        Write-Host "  ESP32-P4 NINA Display - Build Options" -ForegroundColor Cyan
        Write-Host "  ======================================" -ForegroundColor Cyan
        Write-Host ""
        $cleanLabel = if ($FullClean) { "Yes" } else { "No" }
        $cleanColor = if ($FullClean) { "Yellow" } else { "DarkGray" }
        $otaLabel = if ($OTA) { "Yes" } else { "No" }
        $otaColor = if ($OTA) { "Yellow" } else { "DarkGray" }
        Write-Host "  [1] Full Clean:  " -NoNewline; Write-Host $cleanLabel -ForegroundColor $cleanColor
        Write-Host "  [2] OTA Flash:   " -NoNewline; Write-Host $otaLabel -ForegroundColor $otaColor
        Write-Host "  [3] Devices:     " -NoNewline; Write-Host ($Devices -join ", ") -ForegroundColor White
        Write-Host "  [4] IDF Path:    " -NoNewline; Write-Host $IdfPath -ForegroundColor White
        Write-Host "  [5] Family:      " -NoNewline; Write-Host $Family -ForegroundColor White
        Write-Host ""
    }

    $OTA = $true  # Default to OTA enabled in interactive mode
    $menuLoop = $true
    while ($menuLoop) {
        Show-Menu -IdfPath $IdfPath -FullClean $FullClean -OTA $OTA -Devices $Devices -Family $Family
        $selection = Read-Host "  Enter option numbers to toggle (e.g. 1,2), or press Enter to build"
        if ([string]::IsNullOrWhiteSpace($selection)) {
            $menuLoop = $false
            continue
        }
        foreach ($choice in ($selection -split '[,\s]+')) {
            switch ($choice.Trim()) {
                '1' { $FullClean = -not $FullClean }
                '2' { $OTA = -not $OTA }
                '3' {
                    $newDevices = Read-Host "  Devices (comma-separated) [$($Devices -join ', ')]"
                    if (-not [string]::IsNullOrWhiteSpace($newDevices)) { $Devices = ($newDevices -split '[,\s]+') | ForEach-Object { $_.Trim() } | Where-Object { $_ } }
                }
                '4' {
                    $newPath = Read-Host "  IDF Path [$IdfPath]"
                    if (-not [string]::IsNullOrWhiteSpace($newPath)) { $IdfPath = $newPath }
                }
                '5' { $Family = switch ($Family) { 'square' { 'round' } 'round' { 'landscape' } default { 'square' } } }
                default { Write-Host "  Unknown option: $choice" -ForegroundColor Red }
            }
        }
    }

    if ($Family -ne 'square' -and $OTA) { Write-Host "  OTA disabled: no $Family device configured" -ForegroundColor Yellow; $OTA = $false }

    # Show final summary
    $summary = @("Build")
    $summary += "Family=$Family"
    if ($FullClean) { $summary += "FullClean" }
    if ($OTA) { $summary += "OTA -> $($Devices -join ', ')" }
    Write-Host ""
    Write-Host "  Building: $($summary -join ' + ')" -ForegroundColor Cyan
    Write-Host ""
}

# The default OTA target is a square device. Any other family must name its
# devices, so a round or landscape image is never pushed to the default.
if ($OTA -and $Family -ne 'square' -and -not $PSBoundParameters.ContainsKey('Devices')) {
    Write-Error "-OTA with -Family $Family needs -Devices: the default device is a square panel."
    exit 1
}

$ProjectDir = $PSScriptRoot
$BuildDir = Join-Path $ProjectDir "build_$Family"
$SdkConfig = Join-Path $BuildDir "sdkconfig"
$SdkDefaults = "sdkconfig.defaults;sdkconfig.defaults.$Family"

# Verify ESP-IDF path exists
if (-not (Test-Path (Join-Path $IdfPath "export.ps1"))) {
    Write-Error "ESP-IDF not found at $IdfPath. Check the path and try again."
    exit 1
}

# Activate ESP-IDF environment
Write-Host "Activating ESP-IDF environment from $IdfPath ..." -ForegroundColor Cyan
& (Join-Path $IdfPath "export.ps1")
if ($LASTEXITCODE -and $LASTEXITCODE -ne 0) {
    Write-Error "Failed to activate ESP-IDF environment."
    exit 1
}

# Version integrity check
Push-Location $ProjectDir
try {
    $gitDescribe = (git describe --tags --always --dirty 2>$null)
    if ($gitDescribe) { $gitDescribe = $gitDescribe.Trim() } else { $gitDescribe = "" }
} finally {
    Pop-Location
}

$versionTxt = (Get-Content (Join-Path $ProjectDir 'version.txt') -Raw).Trim()
$isDirty = $gitDescribe -match '-dirty$'

# Parse base version from git describe: strip leading v/V, take substring before first '-'
$tagBase = $gitDescribe -replace '^[vV]', ''
$dashIdx = $tagBase.IndexOf('-')
if ($dashIdx -ge 0) { $tagBase = $tagBase.Substring(0, $dashIdx) }

if ($tagBase -match '^\d+\.\d+\.\d+') {
    $tagMismatch = ($tagBase -ne $versionTxt)
} else {
    # Describe returned a bare commit sha (no usable tag) - treat as mismatch
    $tagMismatch = $true
}

Write-Host "Version: version.txt=$versionTxt  git-describe=$gitDescribe" -ForegroundColor Cyan

if ($isDirty -or $tagMismatch) {
    $reasons = @()
    if ($isDirty) { $reasons += "dirty tree" }
    if ($tagMismatch) { $reasons += "git tag base '$tagBase' != version.txt '$versionTxt'" }
    $msg = "version integrity check failed (" + ($reasons -join "; ") + ")."
    if ($Release) {
        Write-Error ("Release build blocked: " + $msg + " Commit/stash changes and create matching tag ``git tag v$versionTxt`` so git describe == v$versionTxt.")
        exit 1
    } else {
        Write-Host ("WARNING: " + $msg) -ForegroundColor Yellow
    }
}

# Full clean if requested or if build dir has a Python mismatch
$CmakeCache = Join-Path $BuildDir "CMakeCache.txt"
if (-not $FullClean -and (Test-Path $CmakeCache)) {
    $cached = Select-String -Path $CmakeCache -Pattern "PYTHON.*=(.+)" -AllMatches | ForEach-Object { $_.Matches[0].Groups[1].Value } | Select-Object -First 1
    $activePython = (Get-Command python -ErrorAction SilentlyContinue).Source
    if ($cached -and $activePython -and ($cached -ne $activePython)) {
        Write-Host "Detected Python mismatch (cached: $cached, active: $activePython). Running fullclean ..." -ForegroundColor Yellow
        $FullClean = $true
    }
}

if ($FullClean) {
    Write-Host "`nRunning fullclean ..." -ForegroundColor Yellow
    Push-Location $ProjectDir
    try {
        idf.py -B $BuildDir fullclean
        # fullclean only removes the build directory; delete that family's
        # sdkconfig too so it regenerates from sdkconfig.defaults plus
        # sdkconfig.defaults.<family>. A stale per-family sdkconfig otherwise
        # overrides the defaults and the build drifts from CI.
        if (Test-Path $SdkConfig) {
            Remove-Item -Force $SdkConfig
            Write-Host "Removed stale $SdkConfig (regenerates from $SdkDefaults)" -ForegroundColor Yellow
        }
    } finally {
        Pop-Location
    }
}

# Build the project
Write-Host "`nBuilding project (family: $Family) ..." -ForegroundColor Cyan
Push-Location $ProjectDir
try {
    idf.py -B $BuildDir -DSDKCONFIG_DEFAULTS="$SdkDefaults" -DSDKCONFIG="$SdkConfig" build
    if ($LASTEXITCODE -ne 0) {
        Write-Error "Build failed."
        exit 1
    }
} finally {
    Pop-Location
}

# Detect the app binary name from the CMake project name
$ProjectDescJson = Join-Path $BuildDir "project_description.json"
if (Test-Path $ProjectDescJson) {
    $projDesc = Get-Content $ProjectDescJson -Raw | ConvertFrom-Json
    $AppBin = Join-Path $BuildDir "$($projDesc.app_bin)"
} else {
    # Fallback: find the largest .bin in build/ that isn't bootloader or partition table
    $AppBin = Get-ChildItem -Path $BuildDir -Filter "*.bin" -File |
              Where-Object { $_.Name -notmatch "bootloader|partition" } |
              Sort-Object Length -Descending |
              Select-Object -First 1 -ExpandProperty FullName
}

if (-not $AppBin -or -not (Test-Path $AppBin)) {
    Write-Error "Missing build artifact: $AppBin"
    exit 1
}

# The app binary is used directly for OTA; no separate firmware/ copy needed
$OtaSize = (Get-Item $AppBin).Length
$OtaSizeMB = [math]::Round($OtaSize / 1MB, 2)

Write-Host "`nBuild successful!" -ForegroundColor Green
Write-Host "  App binary: $AppBin" -ForegroundColor Green
Write-Host "              $OtaSizeMB MB ($OtaSize bytes)" -ForegroundColor Green

# OTA flash to devices if requested (parallel)
if ($OTA) {
    # Device auth: /api/ota requires a valid session cookie.
    if ([string]::IsNullOrEmpty($Password)) {
        $sec = Read-Host -Prompt "Admin password for $($Devices -join ', ')" -AsSecureString
        $bstr = [System.Runtime.InteropServices.Marshal]::SecureStringToBSTR($sec)
        try { $Password = [System.Runtime.InteropServices.Marshal]::PtrToStringBSTR($bstr) }
        finally { [System.Runtime.InteropServices.Marshal]::ZeroFreeBSTR($bstr) }
    }

    Write-Host "`nUploading OTA firmware to $($Devices.Count) devices in parallel ..." -ForegroundColor Cyan

    [array]$jobs = foreach ($Device in $Devices) {
        Start-Job -ArgumentList $Device, $AppBin, $Password -ScriptBlock {
            param($Device, $AppBin, $Password)

            # 1. Login to get session cookie
            $LoginUrl = "http://${Device}/api/login"
            $loginBody = @{ password = $Password } | ConvertTo-Json -Compress
            $loginResp = Invoke-WebRequest -Uri $LoginUrl -Method Post `
                -Body $loginBody -ContentType "application/json" -TimeoutSec 15 `
                -UseBasicParsing
            if ($loginResp.StatusCode -ne 200) {
                throw "login failed: HTTP $($loginResp.StatusCode)"
            }
            $setCookie = $loginResp.Headers['Set-Cookie']
            if ($setCookie -is [array]) { $setCookie = $setCookie[0] }
            if (-not $setCookie -or $setCookie -notmatch 'session=([^;]+)') {
                throw "login succeeded but no session cookie returned"
            }
            $sessionCookie = "session=$($Matches[1])"

            # 2. Upload firmware with session cookie
            $OtaUrl = "http://${Device}/api/ota"
            $fileBytes = [System.IO.File]::ReadAllBytes($AppBin)
            $otaResp = Invoke-WebRequest -Uri $OtaUrl -Method Post `
                -Body $fileBytes `
                -ContentType "application/octet-stream" `
                -Headers @{ Cookie = $sessionCookie } `
                -TimeoutSec 600 -UseBasicParsing
            if ($otaResp.StatusCode -lt 200 -or $otaResp.StatusCode -ge 300) {
                throw "ota upload failed: HTTP $($otaResp.StatusCode)"
            }
        }
    }

    $failed = @()
    foreach ($job in $jobs) {
        $device = $Devices[$jobs.IndexOf($job)]
        Write-Host "  Waiting for $device ..." -ForegroundColor Gray -NoNewline
        $null = $job | Wait-Job
        if ($job.State -eq 'Completed') {
            Write-Host " OK" -ForegroundColor Green
        } else {
            Write-Host " FAILED" -ForegroundColor Red
            $job | Receive-Job -ErrorAction SilentlyContinue | Out-Null
            Write-Host "    $($job.ChildJobs[0].JobStateInfo.Reason)" -ForegroundColor Red
            $failed += $device
        }
        $job | Remove-Job
    }

    if ($failed.Count -gt 0) {
        Write-Error "OTA failed for: $($failed -join ', ')"
        exit 1
    }
    Write-Host "All devices updated successfully!" -ForegroundColor Green
}
