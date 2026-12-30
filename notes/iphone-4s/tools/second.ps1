param([string]$Device, [string]$App = 'appr', [int]$Runs = 2, [int]$At = 100, [int]$First = 420)
# Does a device's second boot reach the lock screen? Each run starts from the state its first boot left, which is kept in
# a5-work\first\<device> (made here with a first boot of -First seconds if missing). Home is pressed at -At seconds, as a
# black screen may just be asleep: shots\second-<device>-<run>.png must show the lock screen. Side by side: two devices at most.
$p = (Resolve-Path "$PSScriptRoot\..\..\..").Path; $s = "$p\EXTERNAL\build\a5-work"; $kept = "$s\first\$Device"
$state = "$s\data\library\records\$($Device.PadRight(32, '0'))\state"; $env:TEST_APP = $App
if (-not (Test-Path $state)) { throw "no test device $Device" }
if (-not (Test-Path "$kept\state")) {
    & "$PSScriptRoot\fresh.ps1" -Record $Device -Seconds $First
    if (-not ((Get-Content "$s\shots\$Device.out" -Raw) -match 'shut down cleanly')) { throw "${Device}: its first boot didn't end cleanly" }
    New-Item -ItemType Directory -Force $kept | Out-Null; Copy-Item $state "$kept\state" -Recurse
}
foreach ($n in 1..$Runs) {
    while (Get-CimInstance Win32_Process -Filter "Name='iOS-Emulator.exe'" | Where-Object { $_.CommandLine -match $Device.PadRight(32, '0') }) { Start-Sleep 1 }
    Get-ChildItem $state -Force | Remove-Item -Recurse -Force; Copy-Item "$kept\state\*" $state -Recurse -Force
    $shot = "$s\shots\second-$Device-$n.png"; Remove-Item $shot -ErrorAction Ignore
    & "$PSScriptRoot\queue.ps1" -Device $Device -Tag "second-$Device-$n-run" -Seconds ($At + 6) -More '--send', "$At",
        '{\"cmd\":\"button\",\"button\":0,\"down\":true}', '--send', "$($At + 0.2)", '{\"cmd\":\"button\",\"button\":0,\"down\":false}',
        '--shot', "$($At + 3)", $shot
    "$Device run ${n}: $((Get-Item $shot -ErrorAction Ignore).Length) bytes; $(Get-Content "$s\shots\second-$Device-$n-run.out" -Tail 1)"
}
