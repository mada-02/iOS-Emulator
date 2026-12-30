param([string[]]$Devices, [string]$App = 'appr', [int]$Seconds = 85)
# badpages.py over a whole boot of each device, side by side: which pages cost which process its signature, and did it reach the lock screen?
$t = $PSScriptRoot; $p = (Resolve-Path "$t\..\..\..").Path; $s = "$p\EXTERNAL\build\a5-work"; $port = 1234; $jobs = @(); $list = $Devices -split ','
foreach ($d in $list) {
    $jobs += Start-Process python -PassThru -WindowStyle Hidden -RedirectStandardOutput "$s\log\bad$d.txt" -RedirectStandardError "$s\log\bad$d.err" -ArgumentList "$t\badpages.py", "$port", "$($Seconds - 8)"
    $jobs += Start-Process powershell -PassThru -WindowStyle Hidden -ArgumentList '-NoProfile', '-ExecutionPolicy', 'Bypass', '-Command',
        "`$env:TEST_APP = '$App'; `$env:IOS_EMULATOR_ENGINE_ARGS = '-gdb tcp:127.0.0.1:$port -S'; & '$t\queue.ps1' -Device $d -Tag bad$d -Seconds $Seconds -More '--shot','$($Seconds - 25)','$s\shots\bad$d-a.png','--shot','$($Seconds - 2)','$s\shots\bad$d-b.png'"
    $port++
}
$jobs | ForEach-Object { $_.WaitForExit(($Seconds + 60) * 1000) | Out-Null }
foreach ($d in $list) {
    "== $d (screenshot bytes: $((Get-Item "$s\shots\bad$d-a.png","$s\shots\bad$d-b.png" -ErrorAction Ignore).Length -join ', '); 9578 is the Apple logo, 4555 a sleeping display)"
    Get-Content "$s\log\bad$d.txt" | Where-Object { $_ -notmatch 'pid 1 ' } | Select-Object -First 30
}
