param(
    [Parameter(Mandatory)][string]$Address,
    [switch]$SkipBuild,
    [switch]$UploadOnly,
    [switch]$CheckOnly
)

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'Continue'
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$DistPath = Join-Path $ProjectRoot 'dist'
$FirmwarePath = Join-Path $DistPath 'firmware.bin'
$Address = $Address.TrimEnd('/')
$WebOptions = @{ MaximumRedirection = 0; UseBasicParsing = $true; DisableKeepAlive = $true }
if ($PSVersionTable.PSVersion.Major -ge 6) { $WebOptions.NoProxy = $true }
$script:StartedAt = Get-Date

function Show-Step {
    param([int]$Number, [int]$Percent, [string]$Text)
    Write-Progress -Activity 'VRG automatic Wi-Fi OTA update' -Status $Text -PercentComplete $Percent
    Write-Host ("[{0}/8] {1}" -f $Number, $Text) -ForegroundColor Cyan
}

function Get-DeviceState {
    $Device = Invoke-RestMethod @WebOptions -Uri "$Address/api/system" -TimeoutSec 8
    if ($Device.app -ne 'VRG Telemetry' -or -not $Device.chipId) { throw 'Unexpected device' }
    return $Device
}

function Wait-Device {
    param([string]$ExpectedVersion, [int]$TimeoutSeconds = 60)
    $Start = Get-Date
    $Deadline = $Start.AddSeconds($TimeoutSeconds)
    Start-Sleep -Seconds 4
    $LastMessage = ''
    do {
        try {
            $State = Get-DeviceState
            if ($State.chipId -eq $Before.chipId -and $State.filesystemReady -and
                $State.version -eq $ExpectedVersion -and $State.uptimeSeconds -le ((Get-Date) - $Start).TotalSeconds + 2) {
                return $State
            }
            $LastMessage = "version=$($State.version), filesystemReady=$($State.filesystemReady)"
        }
        catch {
            $LastMessage = $_.Exception.Message
        }
        Start-Sleep -Seconds 2
    } while ((Get-Date) -lt $Deadline)
    throw "Device did not become ready within $TimeoutSeconds seconds. Last state: $LastMessage"
}

function Get-ProjectVersion {
    $Text = [IO.File]::ReadAllText((Join-Path $ProjectRoot 'include\AppConfig.h'))
    $Match = [Text.RegularExpressions.Regex]::Match($Text, 'constexpr char kVersion\[\] = "([^"]+)";')
    if (-not $Match.Success) { throw 'Project version was not found in include\AppConfig.h' }
    $Match.Groups[1].Value
}

function Save-StationArchive {
    param([string]$BackupPath, [string]$SnapshotPath)
    $root = Split-Path -Parent $BackupPath
    $archive = Join-Path $root 'vrg-history.csv'
    $header = 'time_basis,timestamp_seconds,temperature_c,humidity_percent,light_percent,threshold_percent,uptime_s,free_heap_bytes,max_block_bytes,stack_bytes,rssi_dbm,fragmentation_percent,wifi_disconnects,sensor_errors,reset_reason'
    $now = [DateTimeOffset]::UtcNow.ToUnixTimeSeconds()
    if ($Before.timeSynchronized -and $Before.epoch -and [Math]::Abs($now - [long]$Before.epoch) -gt 600) {
        throw 'Check station and PC clocks before replacing the archive'
    }
    $cutoff = $now - 90 * 86400
    $rows = [Collections.Generic.SortedDictionary[long,string[]]]::new()
    $legacy = @(Get-ChildItem -LiteralPath $root -Directory | Where-Object {
        $_.Name -match '^(before-ota|pre-ota-\d+\.\d+\.\d+)-\d{8}-\d{6}$' -and !$_.LinkType
    } | ForEach-Object {
        $file = Get-Item -LiteralPath (Join-Path $_.FullName 'dht-history.csv') -ErrorAction SilentlyContinue
        if ($file -and !$file.LinkType -and !$file.PSIsContainer) { $file.FullName }
    })
    $files = @($legacy)
    if (Test-Path -LiteralPath $archive) { $files += $archive }
    $files += $SnapshotPath
    foreach ($path in $files) {
        $lines = [IO.File]::ReadAllLines($path)
        if ($lines[0] -ne $header -and $lines[0] -ne 'time_basis,timestamp_seconds,temperature_c,humidity_percent') {
            throw "Unexpected history format in $path"
        }
        foreach ($line in $lines) {
            if (!$line -or $line -eq $lines[0]) { continue }
            $fields = $line.Split(',')
            if ($fields.Count -notin 4,15 -or $fields[0] -notin 'epoch','uptime') { throw "Invalid history row in $path" }
            $stamp = [long]$fields[1]
            if ($fields[0] -eq 'uptime') {
                if ($path -ne $SnapshotPath) { throw "Historical uptime has no date in $path" }
                $stamp += $now - [long]$Before.uptimeSeconds
            }
            if (!$rows.ContainsKey($stamp)) { $rows[$stamp] = [string[]]::new(13) }
            for ($i=2; $i -lt $fields.Count; $i++) {
                if ($fields[$i] -ne '') { $rows[$stamp][$i-2] = $fields[$i] }
            }
        }
    }
    foreach ($name in 'diagnostics.json','gpio-history.json') {
        $path = Join-Path $BackupPath $name
        if (!(Test-Path -LiteralPath $path)) { continue }
        $history = Get-Content -LiteralPath $path -Raw -Encoding UTF8 | ConvertFrom-Json
        foreach ($point in $history.points) {
            $stamp = [long]$point[0]
            if (!$rows.ContainsKey($stamp)) { $rows[$stamp] = [string[]]::new(13) }
            if ($name -eq 'diagnostics.json') {
                for ($i=1; $i -le 9; $i++) { $rows[$stamp][$i+3] = $point[$i] }
            } elseif ($point[2] -ge 0) {
                $rows[$stamp][2] = $point[2]
                $rows[$stamp][3] = $point[-1]
            }
        }
    }
    $out = [Collections.Generic.List[string]]::new()
    $out.Add($header)
    foreach ($entry in $rows.GetEnumerator()) {
        if ($entry.Key -lt $cutoff -or $entry.Key -gt $now) { continue }
        $out.Add("epoch,$($entry.Key),$($entry.Value -join ',')")
    }
    $temp = Join-Path $root 'vrg-history.tmp'
    [IO.File]::WriteAllLines($temp, $out, [Text.UTF8Encoding]::new($false))
    if (Test-Path -LiteralPath $archive) { [IO.File]::Replace($temp, $archive, [NullString]::Value) }
    else { [IO.File]::Move($temp, $archive) }
    # Only retire generated snapshots after their rows are safely in the new archive.
    foreach ($path in $legacy) { Remove-Item -LiteralPath $path }
    Remove-Item -LiteralPath $SnapshotPath
    Write-Host "    CSV: $archive ($($out.Count-1) timestamps, max 90 days)" -ForegroundColor DarkGray
}

function Backup-DeviceData {
    $Stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
    $BackupPath = Join-Path $ProjectRoot "backups\before-ota-$Stamp"
    New-Item -ItemType Directory -Path $BackupPath -Force | Out-Null
    $CsvPath = Join-Path $BackupPath 'dht-history.part'
    $SettingsPath = Join-Path $BackupPath 'settings.json'
    Invoke-WebRequest @WebOptions -Uri "$Address/api/settings" -TimeoutSec 20 -OutFile $SettingsPath
    $Saved = Get-Content -LiteralPath $SettingsPath -Encoding UTF8 -Raw | ConvertFrom-Json
    if (-not $Saved.hostname) { throw 'Invalid settings backup' }
    Invoke-WebRequest @WebOptions -Uri "$Address/api/history.csv" -TimeoutSec 120 -OutFile $CsvPath
    if ((Get-Content -LiteralPath $CsvPath -TotalCount 1) -notlike 'time_basis,timestamp_seconds,*') {
        throw 'Invalid DHT backup'
    }
    if ([version]$Before.version -ge [version]'1.6.8') {
        Invoke-WebRequest @WebOptions -Uri "$Address/api/pc" -TimeoutSec 20 -OutFile (Join-Path $BackupPath 'pc-history.json')
    }
    if ([version]$Before.version -ge [version]'1.6.10') {
        $History = "$Address/api/diagnostics/history"
        Invoke-WebRequest @WebOptions -Uri "${History}?seconds=604800" -TimeoutSec 30 -OutFile (Join-Path $BackupPath 'diagnostics.json')
    }
    if ([version]$Before.version -ge [version]'1.6.11') {
        Invoke-WebRequest @WebOptions -Uri "$Address/api/gpio" -TimeoutSec 15 -OutFile (Join-Path $BackupPath 'gpio.json')
    }
    if ([version]$Before.version -ge [version]'1.6.12') {
        Invoke-WebRequest @WebOptions -Uri "${History}?seconds=604800&modules=1" -TimeoutSec 30 -OutFile (Join-Path $BackupPath 'gpio-history.json')
    }
    Save-StationArchive -BackupPath $BackupPath -SnapshotPath $CsvPath
    Write-Host "    Backup: $BackupPath" -ForegroundColor DarkGray
    $BackupPath
}

function ConvertTo-PlainText {
    param([Security.SecureString]$SecureValue)
    $Pointer = [Runtime.InteropServices.Marshal]::SecureStringToBSTR($SecureValue)
    try {
        [Runtime.InteropServices.Marshal]::PtrToStringBSTR($Pointer)
    }
    finally {
        [Runtime.InteropServices.Marshal]::ZeroFreeBSTR($Pointer)
    }
}

function Escape-CurlConfigValue {
    param([string]$Value)
    $Value.Replace('\', '\\').Replace('"', '\"')
}

function Send-OtaImage {
    param(
        [string]$ImagePath,
        [Management.Automation.PSCredential]$Credential
    )
    if (-not (Test-Path -LiteralPath $ImagePath -PathType Leaf)) { throw "Image not found: $ImagePath" }
    $Curl = Get-Command curl.exe -ErrorAction Stop
    $PlainPassword = ConvertTo-PlainText $Credential.Password
    try {
        $UserValue = Escape-CurlConfigValue ($Credential.UserName + ':' + $PlainPassword)
        $UploadPath = Escape-CurlConfigValue ($ImagePath.Replace('\', '/'))
        $CurlConfig = "user = `"$UserValue`"`nform = `"file=@$UploadPath;type=application/octet-stream`"`n"
        $Response = $CurlConfig | & $Curl.Source --disable --noproxy '*' --connect-timeout 8 --max-time 180 --header 'Expect:' --progress-bar --fail-with-body --show-error --config - "$Address/api/ota/firmware"
        if ($LASTEXITCODE -ne 0) { throw "curl exited with code $LASTEXITCODE while uploading firmware" }
        $JoinedResponse = ($Response -join '')
        if ($JoinedResponse -notmatch 'OTA completed') { throw "Unexpected OTA response: $JoinedResponse" }
        Write-Host "    Device accepted firmware image." -ForegroundColor Green
    }
    finally {
        $PlainPassword = $null
        $CurlConfig = $null
    }
}

function Write-ImageInfo {
    param([string]$Path, [string]$Name)
    $File = Get-Item -LiteralPath $Path
    $Hash = (Get-FileHash -Algorithm SHA256 -LiteralPath $Path).Hash
    Write-Host ("    {0}: {1:N0} bytes, SHA256 {2}" -f $Name, $File.Length, $Hash) -ForegroundColor DarkGray
}

Push-Location $ProjectRoot
try {
    Show-Step 1 3 'Preparing OTA'
    if ($Address -notmatch '^http://[a-zA-Z0-9.-]+(:[0-9]+)?$') {
        throw 'Pass the local HTTP address of the board using -Address'
    }

    Show-Step 2 8 "Checking ESP8266 at $Address"
    $Before = Get-DeviceState
    Write-Host "    Current version: $($Before.version); IP: $($Before.ip); free heap: $($Before.freeHeap)" -ForegroundColor DarkGray
    if (-not $Before.otaEnabled) { throw 'OTA is disabled' }
    if (-not $Before.filesystemReady) { throw 'LittleFS is unavailable. Backup cannot be made.' }

    if ($CheckOnly) {
        if (-not (Test-Path -LiteralPath $FirmwarePath -PathType Leaf)) { throw "Image not found: $FirmwarePath" }
        Write-ImageInfo $FirmwarePath 'firmware.bin'
        Write-Progress -Activity 'VRG automatic Wi-Fi OTA update' -Completed
        Write-Host "CHECK OK: version=$($Before.version), filesystemReady=$($Before.filesystemReady), OTA=$($Before.otaEnabled)" -ForegroundColor Green
        exit 0
    }

    $Credential = Get-Credential -UserName admin -Message "VRG OTA password for $Address"
    if (-not $Credential -or $Credential.Password.Length -lt 8) { throw 'Missing OTA password' }
    Show-Step 3 14 'Backing up DHT history and device settings'
    $BackupPath = Backup-DeviceData

    if (-not $SkipBuild) {
        Show-Step 4 20 'Building firmware with the web dashboard'
        & (Join-Path $PSScriptRoot 'build.ps1') -FirmwareOnly
        if ($LASTEXITCODE -ne 0) { throw "Build script exited with code $LASTEXITCODE" }
    }
    else {
        Show-Step 4 20 'Using the existing firmware from dist'
    }

    $ExpectedVersion = Get-ProjectVersion
    Write-ImageInfo $FirmwarePath 'firmware.bin'
    if ([version]$ExpectedVersion -lt [version]'1.6.8') { throw 'This updater needs a build with an embedded dashboard' }
    if ((Get-Item -LiteralPath $FirmwarePath).Length -gt $Before.freeSketchBytes - 4096) {
        throw 'Firmware will not fit in the OTA slot'
    }

    Show-Step 5 45 "Uploading firmware $ExpectedVersion"
    Send-OtaImage -ImagePath $FirmwarePath -Credential $Credential

    Show-Step 6 80 'Waiting for the updated firmware to restart'
    $Final = Wait-Device -ExpectedVersion $ExpectedVersion -TimeoutSeconds 100
    Write-Host "    Firmware online: version $($Final.version)" -ForegroundColor Green
    if ($UploadOnly) {
        Write-Progress -Activity 'VRG automatic Wi-Fi OTA update' -Completed
        Write-Host "    Backup: $BackupPath"
        exit 0
    }

    Show-Step 7 90 'Checking the embedded dashboard and PC monitor'
    $Html = Invoke-WebRequest @WebOptions -Uri "$Address/" -TimeoutSec 15
    if ($Html.Content -notmatch 'id="pc"') { throw 'Unexpected dashboard' }
    foreach ($Asset in 'app.js', 'app.css') {
        $Tag = (Get-FileHash -LiteralPath (Join-Path $ProjectRoot "data\$Asset") -Algorithm SHA256).Hash.Substring(0, 16)
        if ($Html.Content.IndexOf("/${Asset}?v=$Tag", [StringComparison]::OrdinalIgnoreCase) -lt 0) {
            throw "Dashboard does not match local $Asset"
        }
    }
    $Pc = Invoke-RestMethod @WebOptions -Uri "$Address/api/pc" -TimeoutSec 15
    if (-not $Pc.historyReady) { throw 'PC history is unavailable' }
    $PcPath = Join-Path $BackupPath 'pc-history.json'
    if (Test-Path -LiteralPath $PcPath) {
        $PreviousPc = Get-Content -LiteralPath $PcPath -Raw -Encoding UTF8 | ConvertFrom-Json
        if ($Pc.revision -lt $PreviousPc.revision -or ($PreviousPc.since -and $Pc.revision -lt $PreviousPc.since)) {
            throw 'PC history requires verification. Review the JSON backup.'
        }
    }

    Show-Step 8 97 'Checking saved settings and history'
    $Saved = Get-Content -LiteralPath (Join-Path $BackupPath 'settings.json') -Encoding UTF8 -Raw | ConvertFrom-Json
    $Live = Invoke-RestMethod @WebOptions -Uri "$Address/api/settings" -TimeoutSec 15
    if ($Live.hostname -cne $Saved.hostname -or $Live.sensorIntervalMs -ne $Saved.sensorIntervalMs) {
        throw 'Device settings changed during OTA. Review the backup.'
    }
    if (-not $Final.historyStorageReady -or $Final.historyStoredPoints -lt $Before.historyStoredPoints) {
        throw 'DHT history requires verification. Review the CSV backup.'
    }
    if (-not $Final.otaEnabled) { throw 'OTA not enabled after restart' }

    Write-Progress -Activity 'VRG automatic Wi-Fi OTA update' -Completed
    $Elapsed = [math]::Round(((Get-Date) - $script:StartedAt).TotalSeconds, 1)
    Write-Host ''
    Write-Host 'OTA UPDATE COMPLETED' -ForegroundColor Green
    Write-Host "    Device: $Address"
    Write-Host "    Version: $($Final.version)"
    Write-Host "    LittleFS: $($Final.filesystemUsed) / $($Final.filesystemTotal) bytes"
    Write-Host "    DHT records: $($Final.historyStoredPoints)"
    Write-Host "    Backup: $BackupPath"
    Write-Host "    Time: $Elapsed seconds"
    exit 0
}
catch {
    Write-Progress -Activity 'VRG automatic Wi-Fi OTA update' -Completed
    Write-Host ''
    Write-Host ('ERROR: ' + $_.Exception.Message) -ForegroundColor Red
    if ($Final) { Write-Host "Device is online with version $($Final.version). Check the verification message above." -ForegroundColor Yellow }
    if ($BackupPath) { Write-Host "Backup: $BackupPath" -ForegroundColor Yellow }
    exit 1
}
finally {
    Pop-Location
}
