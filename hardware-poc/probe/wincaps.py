"""Read-only platform capability probe using stock Windows interfaces.

Everything here is a query: CIM/WMI class reads, PnP device enumeration and
registry reads. No method on a vendor WMI class is invoked, no service or
process is touched, and no file outside the probe directory is written.

The whole script is sent to PowerShell as an encoded command so that quoting
cannot break, and it returns one JSON document.
"""

from __future__ import annotations

import base64
import json
import subprocess

_PS_SCRIPT = r"""
[Console]::OutputEncoding = [Text.UTF8Encoding]::new($false)
$ErrorActionPreference = 'Stop'
$out = [ordered]@{}

function Try-Get([scriptblock]$block) {
  try { return [ordered]@{ ok = $true; value = (& $block) } }
  catch { return [ordered]@{ ok = $false; error = $_.Exception.Message; id = $_.FullyQualifiedErrorId } }
}

$out.elevated = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)

$out.os = Try-Get {
  $o = Get-CimInstance Win32_OperatingSystem
  [ordered]@{
    caption = $o.Caption; version = $o.Version; build = $o.BuildNumber
  }
}

$out.machine = Try-Get {
  $p = Get-CimInstance Win32_ComputerSystemProduct
  $b = Get-CimInstance Win32_BIOS
  [ordered]@{ vendor = $p.Vendor; model = $p.Name; bios = $b.SMBIOSBIOSVersion; bios_date = $b.ReleaseDate.ToString('o') }
}

$out.cpu = Try-Get {
  $c = Get-CimInstance Win32_Processor
  [ordered]@{
    name = $c.Name.Trim(); cores = $c.NumberOfCores; threads = $c.NumberOfLogicalProcessors
    max_mhz = $c.MaxClockSpeed; current_mhz_reported = $c.CurrentClockSpeed
    load_percentage = $c.LoadPercentage; socket = $c.SocketDesignation
  }
}

$out.display_devices = Try-Get {
  @(Get-PnpDevice -Class Display -ErrorAction Stop | ForEach-Object {
    [ordered]@{ status = "$($_.Status)"; name = $_.FriendlyName; hardware_id = ($_.InstanceId -split '\\')[1]; problem = "$($_.Problem)" }
  })
}

$out.nvidia_pci_function_present = Try-Get {
  $k = Get-ChildItem 'HKLM:\SYSTEM\CurrentControlSet\Enum\PCI' -ErrorAction Stop |
       Where-Object { $_.PSChildName -like 'VEN_10DE*' }
  [bool]$k
}

$out.acpi_fan_devices = Try-Get {
  @(Get-ChildItem 'HKLM:\SYSTEM\CurrentControlSet\Enum\ACPI' -ErrorAction Stop |
    Where-Object { $_.PSChildName -like 'PNP0C0B*' }).Count
}

$out.win32_fan = Try-Get { @(Get-CimInstance Win32_Fan -ErrorAction Stop).Count }
$out.win32_temperature_probe = Try-Get { @(Get-CimInstance Win32_TemperatureProbe -ErrorAction Stop).Count }

$out.acpi_thermal_zone_wmi = Try-Get {
  @(Get-CimInstance -Namespace root/wmi -ClassName MSAcpi_ThermalZoneTemperature -ErrorAction Stop |
    ForEach-Object { [ordered]@{ name = $_.InstanceName; current_temperature = $_.CurrentTemperature } })
}

$out.asus_wmi_schema = Try-Get {
  $c = Get-CimClass -Namespace root/wmi -ClassName AsusAtkWmi_WMNB -ErrorAction Stop
  [ordered]@{ methods = @($c.CimClassMethods | ForEach-Object { $_.Name }); invoked = $false }
}

$out.battery = Try-Get {
  $b = Get-CimInstance Win32_Battery -ErrorAction Stop | Select-Object -First 1
  [ordered]@{
    name = $b.Name; status = $b.BatteryStatus; charge_percent = $b.EstimatedChargeRemaining
    design_voltage_mv = $b.DesignVoltage
  }
}

$out.battery_status_wmi = Try-Get {
  $s = Get-CimInstance -Namespace root/wmi -ClassName BatteryStatus -ErrorAction Stop | Select-Object -First 1
  [ordered]@{
    power_online = $s.PowerOnline; charging = $s.Charging; discharging = $s.Discharging
    charge_rate = $s.ChargeRate; discharge_rate = $s.DischargeRate
  }
}

$out | ConvertTo-Json -Depth 8 -Compress
"""


def collect() -> dict:
    """Run the capability script and return the parsed JSON document."""
    encoded = base64.b64encode(_PS_SCRIPT.encode("utf-16-le")).decode("ascii")
    proc = subprocess.run(
        [
            "powershell.exe",
            "-NoProfile",
            "-NonInteractive",
            "-EncodedCommand",
            encoded,
        ],
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=120,
        creationflags=0x08000000,  # CREATE_NO_WINDOW
    )
    if proc.returncode != 0:
        return {"ok": False, "error": (proc.stderr or "").strip()[:2000]}
    try:
        return {"ok": True, "data": json.loads(proc.stdout.strip())}
    except json.JSONDecodeError as exc:
        return {"ok": False, "error": f"invalid JSON: {exc}", "stdout_head": proc.stdout[:500]}


if __name__ == "__main__":  # pragma: no cover - manual inspection
    print(json.dumps(collect(), indent=2, ensure_ascii=False))
