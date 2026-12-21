# Read public PnP properties only. -Replay returns the same JSON without querying Windows.
[CmdletBinding()]
param([string]$Replay)
$ErrorActionPreference = 'Stop'

function Get-OmCamera {
    $disks = Get-CimInstance Win32_DiskDrive | Where-Object { $_.PNPDeviceID -like 'USBSTOR\*' }
    $byParent = @{}
    foreach ($disk in $disks) {
        $parent = (Get-PnpDeviceProperty -InstanceId $disk.PNPDeviceID -KeyName DEVPKEY_Device_Parent).Data
        if ($parent -notmatch '^USB\\VID_(33A2|07B4)&PID_([0-9A-F]{4})') { continue }
        # Use the full instance path only in memory to group LUNs, never in output.
        $byParent[$parent] += @($disk)
    }
    foreach ($id in $byParent.Keys) {
        $units = $byParent[$id] | Sort-Object SCSILogicalUnit
        $props = Get-PnpDeviceProperty -InstanceId $id
        [pscustomobject]@{
            usbHardwareId = ($props | Where-Object KeyName -eq DEVPKEY_Device_HardwareIds).Data[0]
            usbModel = ($props | Where-Object KeyName -eq DEVPKEY_Device_BusReportedDeviceDesc).Data
            service = ($props | Where-Object KeyName -eq DEVPKEY_Device_Service).Data
            diskModel = @($units)[0].Model
            storageRevision = @($units)[0].FirmwareRevision
            luns = @($units.SCSILogicalUnit)
        }
    }
}

if ($Replay) {
    $snapshot = Get-Content -LiteralPath $Replay -Raw -Encoding UTF8 | ConvertFrom-Json
    if ($snapshot.cameras -isnot [array]) { throw 'Expected a snapshot with a cameras array.' }
} else {
    $snapshot = [pscustomobject]@{ cameras = @(Get-OmCamera) }
}
ConvertTo-Json -InputObject $snapshot -Depth 5
