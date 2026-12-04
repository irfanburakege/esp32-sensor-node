# Opens and closes the local MQTT broker (Mosquitto) for development sessions.
#   setup   one time: let Mosquitto listen on the network, add a firewall rule (off), manual start
#   on      start developing: start Mosquitto + open port 1883 (Private networks only)
#   off     done: close port 1883 + stop Mosquitto, so nothing listens on other Wi-Fi networks
#   status  show whether the broker runs and the port is open
# Changing services and the firewall needs admin rights, so the script asks for them itself.
param([ValidateSet("setup", "on", "off", "status")][string]$Action = "status")

$Rule = "Mosquitto MQTT (dev only)"
$Conf = "C:\Program Files\mosquitto\mosquitto.conf"

function Show-Status {
    $svc = Get-Service mosquitto
    $fw = Get-NetFirewallRule -DisplayName $Rule -ErrorAction SilentlyContinue
    Write-Host "Mosquitto service : $($svc.Status) (start: $($svc.StartType))"
    Write-Host "Firewall port 1883: $(if ($fw -and $fw.Enabled -eq 'True') { 'OPEN (Private networks)' } else { 'closed' })"
}

if ($Action -eq "status") { Show-Status; exit }

# Not admin yet? Start this same script again as admin (Windows shows a Yes/No prompt).
$admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole(
    [Security.Principal.WindowsBuiltInRole]::Administrator)
if (-not $admin) {
    Start-Process powershell -Verb RunAs -Wait -ArgumentList "-ExecutionPolicy Bypass -File `"$PSCommandPath`" $Action"
    Show-Status
    exit
}

switch ($Action) {
    "setup" {
        if (-not (Select-String -Path $Conf -Pattern '^listener 1883' -Quiet)) {
            Add-Content -Path $Conf -Value @(
                "",
                "# ESP32 sensor node: listen on the home network too (not only this PC).",
                "# No username: OK on a home LAN while developing; a real plant would use users + TLS.",
                "listener 1883",
                "allow_anonymous true")
        }
        if (-not (Get-NetFirewallRule -DisplayName $Rule -ErrorAction SilentlyContinue)) {
            New-NetFirewallRule -DisplayName $Rule -Direction Inbound -Protocol TCP -LocalPort 1883 `
                -Profile Private -Action Allow -Enabled False | Out-Null
        }
        Set-Service mosquitto -StartupType Manual    # no longer starts by itself with Windows
        Stop-Service mosquitto
    }
    "on" {
        Start-Service mosquitto
        Enable-NetFirewallRule -DisplayName $Rule
    }
    "off" {
        Disable-NetFirewallRule -DisplayName $Rule
        Stop-Service mosquitto
    }
}
