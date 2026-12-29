param(
    [Parameter(Mandatory)][string]$Port,
    [switch]$InitFileSystem,
    [string]$PlatformIOExe = ''
)
$ErrorActionPreference = 'Stop'
$ProjectRoot = Split-Path -Parent $PSScriptRoot
if (-not $PlatformIOExe) {
    $Command = Get-Command platformio -ErrorAction SilentlyContinue
    if ($Command) {
        $PlatformIOExe = $Command.Source
    }
    else {
        throw 'PlatformIO не найден. Передайте -PlatformIOExe C:\путь\platformio.exe'
    }
}
$Action = if ($InitFileSystem) { 'Write firmware and REPLACE LittleFS, erasing stored history' } else { 'Write firmware only' }
$Answer = Read-Host "$Action via $Port. Type YES to continue"
if ($Answer -cne 'YES') {
    Write-Host 'Отменено. Плата не изменена.'
    exit 1
}
Push-Location $ProjectRoot
try {
    & $PlatformIOExe run --target upload --upload-port $Port
    if ($LASTEXITCODE -ne 0) { throw "Firmware upload failed: $LASTEXITCODE" }
    if ($InitFileSystem) {
        & $PlatformIOExe run --target uploadfs --upload-port $Port
        if ($LASTEXITCODE -ne 0) { throw "LittleFS upload failed: $LASTEXITCODE" }
    }
}
finally {
    Pop-Location
}
