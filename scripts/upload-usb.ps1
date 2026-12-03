param(
    [string]$Port = 'COM5',
    [string]$PlatformIOExe = ''
)
$ErrorActionPreference = 'Stop'
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$KnownCodexPlatformIO = 'C:\Users\Admin\Documents\Codex\2026-11-02\esp-x20\outputs\ESP_DIAGNOSTICS\.venv\Scripts\platformio.exe'
if (-not $PlatformIOExe) {
    $Command = Get-Command platformio -ErrorAction SilentlyContinue
    if ($Command) {
        $PlatformIOExe = $Command.Source
    }
    elseif (Test-Path -LiteralPath $KnownCodexPlatformIO) {
        $PlatformIOExe = $KnownCodexPlatformIO
    }
    else {
        throw 'PlatformIO не найден. Передайте -PlatformIOExe C:\путь\platformio.exe'
    }
}
$Answer = Read-Host "Записать firmware и LittleFS через $Port? Введите YES"
if ($Answer -cne 'YES') {
    Write-Host 'Отменено. Плата не изменена.'
    exit 1
}
Push-Location $ProjectRoot
try {
    & $PlatformIOExe run --target upload --upload-port $Port
    & $PlatformIOExe run --target uploadfs --upload-port $Port
}
finally {
    Pop-Location
}
