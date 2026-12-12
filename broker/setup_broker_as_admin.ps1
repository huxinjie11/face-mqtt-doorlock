<#
 One-shot elevated setup for Mosquitto (LAN access + anonymous).
 Works with Windows PowerShell 5.1 and PowerShell 7 (ASCII only, no BOM issues).

 1. backup + rewrite mosquitto.conf (listener 0.0.0.0:1883, allow_anonymous true)
 2. restart mosquitto service
 3. firewall allow inbound TCP 1883 (all profiles)
#>

$ErrorActionPreference = "Stop"
$conf = "C:\Program Files\mosquitto\mosquitto.conf"
$log  = Join-Path $env:TEMP "mosquitto_door_setup.log"

function Say($msg) {
    Write-Host $msg
    Add-Content -LiteralPath $log -Value ("[" + (Get-Date -Format "HH:mm:ss") + "] " + $msg)
}

Say "=== configure mosquitto ==="

if (-not (Test-Path -LiteralPath $conf)) {
    Say "ERROR: $conf not found"
    exit 1
}

$bak = "$conf.bak"
if (-not (Test-Path -LiteralPath $bak)) {
    Copy-Item -LiteralPath $conf -Destination $bak -Force
    Say "backup -> $bak"
}

$lines = @(
    "# CX-ESP32S3 door demo config",
    "listener 1883 0.0.0.0",
    "allow_anonymous true",
    "persistence false",
    "log_dest file C:\Program Files\mosquitto\mosquitto.log"
)
Set-Content -LiteralPath $conf -Value $lines
Say "config written: listener 0.0.0.0:1883 + allow_anonymous"

Restart-Service -Name mosquitto -Force
Start-Sleep -Seconds 2
Say ("service status: " + (Get-Service -Name mosquitto).Status)

netsh advfirewall firewall delete rule name="mosquitto-door-1883" | Out-Null
netsh advfirewall firewall add rule name="mosquitto-door-1883" dir=in action=allow protocol=TCP localport=1883 profile=any | Out-Null
Say "firewall rule added: TCP 1883 inbound, profile=any"

$net = Get-NetTCPConnection -LocalPort 1883 -State Listen -ErrorAction SilentlyContinue
if ($net) {
    Say ("listening: " + ($net.LocalAddress -join ", ") + ":1883")
} else {
    Say "WARNING: nothing listening on 1883"
}

Say "=== done ==="
Start-Sleep -Seconds 3
