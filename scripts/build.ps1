param(
    [string]$PlatformIOExe = '',
    [switch]$FirmwareOnly
)
$ErrorActionPreference = 'Stop'
$ProjectRoot = Split-Path -Parent $PSScriptRoot
if (-not $PlatformIOExe) {
    $Command = Get-Command platformio -ErrorAction SilentlyContinue
    if ($Command) {
        $PlatformIOExe = $Command.Source
    }
    else {
        throw 'PlatformIO was not found. Pass -PlatformIOExe C:\path\platformio.exe'
    }
}
Push-Location $ProjectRoot
try {
    & $PlatformIOExe run
    if ($LASTEXITCODE -ne 0) {
        throw "Firmware build failed with exit code $LASTEXITCODE"
    }
    if (-not $FirmwareOnly) {
        & $PlatformIOExe run --target buildfs
        if ($LASTEXITCODE -ne 0) {
            throw "LittleFS build failed with exit code $LASTEXITCODE"
        }
    }
    $Dist = Join-Path $ProjectRoot 'dist'
    New-Item -ItemType Directory -Path $Dist -Force | Out-Null
    Copy-Item -LiteralPath '.pio\build\nodemcuv2\firmware.bin' -Destination (Join-Path $Dist 'firmware.bin') -Force
    Write-Host 'Firmware and dashboard: dist\firmware.bin'
    if (-not $FirmwareOnly) {
        Copy-Item -LiteralPath '.pio\build\nodemcuv2\littlefs.bin' -Destination (Join-Path $Dist 'littlefs.bin') -Force
        Write-Host 'Recovery filesystem: dist\littlefs.bin'
    }
}
finally {
    Pop-Location
}
