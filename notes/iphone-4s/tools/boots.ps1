param([string[]]$Runs, [int]$Seconds = 80, [int[]]$Shots = @(60, 78))
# Real boots side by side (not for speed), each "device:app[:ENV=value]": shots\boots.png has their screenshots in a row.
$t = $PSScriptRoot; $p = (Resolve-Path "$t\..\..\..").Path; $s = "$p\EXTERNAL\build\a5-work"; $png = @(); $jobs = @()
foreach ($r in ($Runs -split ',')) {
    $device, $app, $var = $r.Split(':'); $tag = "boot-$device-$app"; $more = ''
    foreach ($at in $Shots) { $f = "$s\shots\$tag-$at.png"; Remove-Item $f -ErrorAction Ignore; $png += $f; $more += ",'--shot','$at','$f'" }
    $set = if ($var) { $n, $v = $var.Split('='); "`$env:$n = '$v'; " } else { '' }
    $jobs += Start-Process powershell -PassThru -WindowStyle Hidden -ArgumentList '-NoProfile', '-ExecutionPolicy', 'Bypass', '-Command',
        "$set`$env:TEST_APP = '$app'; & '$t\queue.ps1' -Device $device -Tag $tag -Seconds $Seconds -More $($more.Substring(1))"
}
$jobs | ForEach-Object { $_.WaitForExit(($Seconds + 60) * 1000) | Out-Null }
python -I "$t\montage.py" "$s\shots\boots.png" @($png | Where-Object { Test-Path $_ })
"in order: " + (($png | ForEach-Object { (Get-Item $_ -ErrorAction Ignore).BaseName }) -join ' ')
