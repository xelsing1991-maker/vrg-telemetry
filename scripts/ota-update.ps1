param(
    [string]$Address = 'http://192.168.1.101',
    [switch]$SkipBuild,
    [switch]$CheckOnly
)

$ErrorActionPreference = 'Stop'
$ProgressPreference = 'Continue'
$ProjectRoot = Split-Path -Parent $PSScriptRoot
$CredentialPath = Join-Path $PSScriptRoot '.ota-credential.xml'
$DistPath = Join-Path $ProjectRoot 'dist'
$FirmwarePath = Join-Path $DistPath 'firmware.bin'
$FilesystemPath = Join-Path $DistPath 'littlefs.bin'
$script:StartedAt = Get-Date

function Show-Step {
    param([int]$Number, [int]$Percent, [string]$Text)
    Write-Progress -Activity 'VRG automatic Wi-Fi OTA update' -Status $Text -PercentComplete $Percent
    Write-Host ("[{0}/8] {1}" -f $Number, $Text) -ForegroundColor Cyan
}

function Get-DeviceState {
    Invoke-RestMethod -Uri "$Address/api/system" -TimeoutSec 8
}

function Wait-Device {
    param([string]$ExpectedVersion, [int]$TimeoutSeconds = 60)
    $Deadline = (Get-Date).AddSeconds($TimeoutSeconds)
    $LastMessage = ''
    do {
        try {
            $State = Get-DeviceState
            if ($State.filesystemReady -and (!$ExpectedVersion -or $State.version -eq $ExpectedVersion)) {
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

function Backup-DeviceData {
    $Stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
    $BackupPath = Join-Path $ProjectRoot "backups\before-ota-$Stamp"
    New-Item -ItemType Directory -Path $BackupPath -Force | Out-Null
    Invoke-WebRequest -Uri "$Address/api/history.csv" -UseBasicParsing -TimeoutSec 20 -OutFile (Join-Path $BackupPath 'dht-history.csv')
    Invoke-WebRequest -Uri "$Address/api/settings" -UseBasicParsing -TimeoutSec 20 -OutFile (Join-Path $BackupPath 'settings.json')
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
        [ValidateSet('firmware', 'filesystem')][string]$Target,
        [Management.Automation.PSCredential]$Credential
    )
    if (-not (Test-Path -LiteralPath $ImagePath -PathType Leaf)) { throw "Image not found: $ImagePath" }
    $Curl = Get-Command curl.exe -ErrorAction Stop
    $PlainPassword = ConvertTo-PlainText $Credential.Password
    try {
        $UserValue = Escape-CurlConfigValue ($Credential.UserName + ':' + $PlainPassword)
        $UploadPath = Escape-CurlConfigValue ($ImagePath.Replace('\', '/'))
        $CurlConfig = "user = `"$UserValue`"`nform = `"file=@$UploadPath;type=application/octet-stream`"`n"
        $Response = $CurlConfig | & $Curl.Source --progress-bar --fail-with-body --show-error --config - "$Address/api/ota/$Target"
        if ($LASTEXITCODE -ne 0) { throw "curl exited with code $LASTEXITCODE while uploading $Target" }
        $JoinedResponse = ($Response -join '')
        if ($JoinedResponse -notmatch 'OTA completed') { throw "Unexpected OTA response: $JoinedResponse" }
        Write-Host "    Device accepted $Target image." -ForegroundColor Green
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
    Show-Step 1 3 'Checking encrypted OTA credential'
    if (-not (Test-Path -LiteralPath $CredentialPath -PathType Leaf)) {
        throw "Encrypted credential is missing: $CredentialPath"
    }
    $Credential = Import-Clixml -LiteralPath $CredentialPath
    if ($Credential -isnot [Management.Automation.PSCredential]) { throw 'Encrypted credential file is invalid' }

    Show-Step 2 8 'Checking ESP8266 at 192.168.1.101'
    $Before = Get-DeviceState
    Write-Host "    Current version: $($Before.version); IP: $($Before.ip); free heap: $($Before.freeHeap)" -ForegroundColor DarkGray

    if ($CheckOnly) {
        if (-not (Test-Path -LiteralPath $FirmwarePath -PathType Leaf)) { throw "Image not found: $FirmwarePath" }
        if (-not (Test-Path -LiteralPath $FilesystemPath -PathType Leaf)) { throw "Image not found: $FilesystemPath" }
        Write-ImageInfo $FirmwarePath 'firmware.bin'
        Write-ImageInfo $FilesystemPath 'littlefs.bin'
        $Gif = Invoke-WebRequest -Uri "$Address/cat.gif" -UseBasicParsing -TimeoutSec 25
        Write-Progress -Activity 'VRG automatic Wi-Fi OTA update' -Completed
        Write-Host "CHECK OK: version=$($Before.version), filesystemReady=$($Before.filesystemReady), cat.gif=$($Gif.RawContentLength) bytes" -ForegroundColor Green
        exit 0
    }

    Show-Step 3 14 'Backing up DHT history and device settings'
    $BackupPath = Backup-DeviceData

    if (-not $SkipBuild) {
        Show-Step 4 20 'Building firmware and LittleFS'
        & (Join-Path $PSScriptRoot 'build.ps1')
        if ($LASTEXITCODE -ne 0) { throw "Build script exited with code $LASTEXITCODE" }
    }
    else {
        Show-Step 4 20 'Using existing images from dist'
    }

    $ExpectedVersion = Get-ProjectVersion
    Write-ImageInfo $FirmwarePath 'firmware.bin'
    Write-ImageInfo $FilesystemPath 'littlefs.bin'

    Show-Step 5 45 "Uploading firmware $ExpectedVersion"
    Send-OtaImage -ImagePath $FirmwarePath -Target firmware -Credential $Credential

    Show-Step 6 58 'Waiting for firmware reboot'
    $AfterFirmware = Wait-Device -ExpectedVersion $ExpectedVersion -TimeoutSeconds 70
    Write-Host "    Firmware online: version $($AfterFirmware.version)" -ForegroundColor Green

    Show-Step 7 66 'Uploading LittleFS web interface'
    Send-OtaImage -ImagePath $FilesystemPath -Target filesystem -Credential $Credential

    Show-Step 8 90 'Waiting for LittleFS reboot and verifying assets'
    $Final = Wait-Device -ExpectedVersion $ExpectedVersion -TimeoutSeconds 80
    $Html = Invoke-WebRequest -Uri "$Address/" -UseBasicParsing -TimeoutSec 15
    $Css = Invoke-WebRequest -Uri "$Address/app.css" -UseBasicParsing -TimeoutSec 15
    $Gif = Invoke-WebRequest -Uri "$Address/cat.gif" -UseBasicParsing -TimeoutSec 25
    if ($Html.StatusCode -ne 200 -or $Css.StatusCode -ne 200 -or $Gif.StatusCode -ne 200) {
        throw 'Final web asset verification failed'
    }
    if ($Gif.Headers['Content-Type'] -notlike 'image/gif*' -or $Gif.RawContentLength -lt 1000) {
        throw "cat.gif verification failed: type=$($Gif.Headers['Content-Type']), bytes=$($Gif.RawContentLength)"
    }

    Write-Progress -Activity 'VRG automatic Wi-Fi OTA update' -Completed
    $Elapsed = [math]::Round(((Get-Date) - $script:StartedAt).TotalSeconds, 1)
    Write-Host ''
    Write-Host 'OTA UPDATE COMPLETED' -ForegroundColor Green
    Write-Host "    Device: $Address"
    Write-Host "    Version: $($Final.version)"
    Write-Host "    LittleFS: $($Final.filesystemUsed) / $($Final.filesystemTotal) bytes"
    Write-Host "    cat.gif: $($Gif.RawContentLength) bytes"
    Write-Host "    Backup: $BackupPath"
    Write-Host "    Time: $Elapsed seconds"
    exit 0
}
catch {
    Write-Progress -Activity 'VRG automatic Wi-Fi OTA update' -Completed
    Write-Host ''
    Write-Host ('ERROR: ' + $_.Exception.Message) -ForegroundColor Red
    Write-Host 'The device was not modified after the failed stage unless an OTA image had already been accepted.' -ForegroundColor Yellow
    exit 1
}
finally {
    Pop-Location
}
