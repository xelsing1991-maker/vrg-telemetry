param(
    [string]$PlatformIOExe = ''
)
$ErrorActionPreference = 'Stop'
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$KnownCodexPlatformIO = 'C:\Users\Admin\Documents\Codex\2026-11-02\esp-x20\outputs\ESP_DIAGNOSTICS\.venv\Scripts\platformio.exe'

function Update-ProjectVersion {
    $VersionPath = Join-Path $ProjectRoot 'include\AppConfig.h'
    $OriginalContent = [IO.File]::ReadAllText($VersionPath, [Text.Encoding]::UTF8)
    $Pattern = 'constexpr char kVersion\[\] = "(\d+)\.(\d+)\.(\d+)";'
    $Match = [Text.RegularExpressions.Regex]::Match($OriginalContent, $Pattern)
    if (-not $Match.Success) { throw "Version not found in $VersionPath" }
    $CurrentVersion = $Match.Groups[1].Value + '.' + $Match.Groups[2].Value + '.' + $Match.Groups[3].Value
    $NextVersion = $Match.Groups[1].Value + '.' + $Match.Groups[2].Value + '.' + ([int]$Match.Groups[3].Value + 1)
    $Replacement = 'constexpr char kVersion[] = "' + $NextVersion + '";'
    $UpdatedContent = $OriginalContent.Substring(0, $Match.Index) + $Replacement +
        $OriginalContent.Substring($Match.Index + $Match.Length)
    $Utf8NoBom = New-Object -TypeName System.Text.UTF8Encoding -ArgumentList $false
    [IO.File]::WriteAllText($VersionPath, $UpdatedContent, $Utf8NoBom)
    return [pscustomobject]@{ Path = $VersionPath; OriginalContent = $OriginalContent; Current = $CurrentVersion; Next = $NextVersion }
}

function Restore-ProjectVersion {
    param($VersionChange)
    if (-not $VersionChange) { return }
    $Utf8NoBom = New-Object -TypeName System.Text.UTF8Encoding -ArgumentList $false
    [IO.File]::WriteAllText($VersionChange.Path, $VersionChange.OriginalContent, $Utf8NoBom)
}
if (-not $PlatformIOExe) {
    $Command = Get-Command platformio -ErrorAction SilentlyContinue
    if ($Command) {
        $PlatformIOExe = $Command.Source
    }
    elseif (Test-Path -LiteralPath $KnownCodexPlatformIO) {
        $PlatformIOExe = $KnownCodexPlatformIO
    }
    else {
        throw 'PlatformIO was not found. Pass -PlatformIOExe C:\path\platformio.exe'
    }
}
$VersionChange = $null
Push-Location $ProjectRoot
try {
    $VersionChange = Update-ProjectVersion
    Write-Host "Version incremented: $($VersionChange.Current) -> $($VersionChange.Next)"
    & $PlatformIOExe run
    if ($LASTEXITCODE -ne 0) {
        throw "Firmware build failed with exit code $LASTEXITCODE"
    }
    & $PlatformIOExe run --target buildfs
    if ($LASTEXITCODE -ne 0) {
        throw "LittleFS build failed with exit code $LASTEXITCODE"
    }
    $Dist = Join-Path $ProjectRoot 'dist'
    New-Item -ItemType Directory -Path $Dist -Force | Out-Null
    Copy-Item -LiteralPath '.pio\build\nodemcuv2\firmware.bin' -Destination (Join-Path $Dist 'firmware.bin') -Force
    Copy-Item -LiteralPath '.pio\build\nodemcuv2\littlefs.bin' -Destination (Join-Path $Dist 'littlefs.bin') -Force
    Write-Host 'Firmware: .pio\build\nodemcuv2\firmware.bin'
    Write-Host 'LittleFS:  .pio\build\nodemcuv2\littlefs.bin'
    Write-Host 'Output copies: dist\firmware.bin and dist\littlefs.bin'
}
catch {
    Restore-ProjectVersion $VersionChange
    if ($VersionChange) { Write-Host "Build failed. Version restored to $($VersionChange.Current)." }
    throw
}
finally {
    Pop-Location
}
