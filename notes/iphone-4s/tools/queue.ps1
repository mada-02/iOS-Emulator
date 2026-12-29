param([string]$Device, [string]$Tag, [int]$Seconds, [string[]]$More = @())
# run.ps1, once no other run holds the device.
$p = (Resolve-Path "$PSScriptRoot\..\..\..").Path; $s = "$p\EXTERNAL\build\a5-work"; $id = $Device.PadRight(32,'0')
while (Get-CimInstance Win32_Process -Filter "Name='iOS-Emulator.exe'" | Where-Object { $_.CommandLine -match $id }) { Start-Sleep 1 }
& "$PSScriptRoot\run.ps1" -Device $id -Tag $Tag -Seconds $Seconds -More $More *> "$s\shots\$Tag.log"
