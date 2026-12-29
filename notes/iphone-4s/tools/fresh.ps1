param([string]$Record, [int]$Seconds = 270, [int]$Every = 60, [switch]$Keep, [string[]]$Extra = @())
# Boots a test device, from its freshly prepared state unless -Keep, with a screenshot every -Every seconds.
$p = (Resolve-Path "$PSScriptRoot\..\..\..").Path; $s = "$p\EXTERNAL\build\a5-work"
$state = Join-Path $s ("data\library\records\" + $Record.PadRight(32, '0') + "\state")
if ($state -notlike "$s\data\library\records\*") { throw "not a test device: $state" }
while (Get-CimInstance Win32_Process -Filter "Name='iOS-Emulator.exe'" | Where-Object { $_.CommandLine -match $Record.PadRight(32, '0') }) { Start-Sleep 1 }   # a run still stopping
if (-not $Keep) { Get-ChildItem $state -Force -ErrorAction SilentlyContinue | Remove-Item -Recurse -Force }
Get-ChildItem "$s\shots" -Filter "$Record-*.png" | Remove-Item
$more = for ($t = $Every; $t -lt $Seconds; $t += $Every) { '--shot'; "$t"; "$s\shots\$Record-{0:000}.png" -f $t }
& "$PSScriptRoot\queue.ps1" -Device $Record -Tag $Record -Seconds $Seconds -More ($more + $Extra)
