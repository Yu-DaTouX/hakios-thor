# List USB devices (present or not) whose last arrival is newer than the given time (round-trip "o" format)
param([string]$Since)
$t = [DateTime]::Parse($Since)
Get-PnpDevice | Where-Object { $_.InstanceId -like 'USB\*' } | ForEach-Object {
  $a = (Get-PnpDeviceProperty -InstanceId $_.InstanceId -KeyName DEVPKEY_Device_LastArrivalDate -ErrorAction SilentlyContinue).Data
  if ($a -and $a -gt $t) {
    [pscustomobject]@{ Arrival = $a.ToString('HH:mm:ss'); Status = $_.Status; Name = $_.FriendlyName; Id = $_.InstanceId }
  }
} | Sort-Object Arrival | Format-Table -AutoSize | Out-String -Width 220
