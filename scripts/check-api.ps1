param(
    [string]$Address = 'http://192.168.1.101'
)
$ErrorActionPreference = 'Stop'
$System = Invoke-RestMethod -Uri "$Address/api/system" -TimeoutSec 10
$Sensor = Invoke-RestMethod -Uri "$Address/api/sensor" -TimeoutSec 10
[pscustomobject]@{
    App = $System.app
    Version = $System.version
    IP = $System.ip
    FreeHeap = $System.freeHeap
    SensorValid = $Sensor.valid
    Temperature = $Sensor.temperature
    Humidity = $Sensor.humidity
    SensorErrors = $Sensor.errors
} | Format-List

