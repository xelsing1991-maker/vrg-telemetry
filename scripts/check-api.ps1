param([Parameter(Mandatory)][string]$Address)
$ErrorActionPreference = 'Stop'
$Address = $Address.TrimEnd('/')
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
