# Prints the COM port of the board whose USB serial number is $env:BOARD_SERIAL (its MAC address, without colons).
if (-not $env:BOARD_SERIAL) { exit 1 }
Get-PnpDevice -PresentOnly -Class Ports | Where-Object { $_.InstanceId -match 'VID_303A' } | ForEach-Object {
  $parent = (Get-PnpDeviceProperty -InstanceId $_.InstanceId -KeyName DEVPKEY_Device_Parent).Data
  if (($parent -replace ':', '') -match ($env:BOARD_SERIAL + '$') -and $_.FriendlyName -match '\((COM\d+)\)') { $Matches[1] }
} | Select-Object -First 1
