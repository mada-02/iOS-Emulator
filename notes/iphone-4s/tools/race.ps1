param([string]$App, [int]$Rounds = 3, [int]$Seconds = 22, [string[]]$Devices = @('240','241'))
# Boots devices (-Devices '240,241') side by side, over and over, and prints the panics and dbg.py's dumps (kept as log\race-<n>-<device>.log).
$s = (Resolve-Path "$PSScriptRoot\..\..\..\EXTERNAL\build\a5-work").Path; $env:IOS_EMULATOR_DATA = "$s\data"; $Devices = $Devices -split ','
foreach ($n in 1..$Rounds) {
    $runs = foreach ($d in $Devices) { $id = $d.PadRight(32,'0'); $p = Start-Process "$s\$App\iOS-Emulator.exe" -ArgumentList '--run',$id,'--seconds',"$Seconds" -NoNewWindow -PassThru -RedirectStandardOutput "$s\log\race-$d.out" -RedirectStandardError "$s\log\race-$d.err"; $null = $p.Handle; [pscustomobject]@{ P = $p; D = $d; Id = $id } }
    foreach ($r in $runs) { $r.P.WaitForExit()
        $panic = Select-String "$s\data\library\records\$($r.Id)\state\serial.log" -Pattern 'panic\(' | Select-Object -First 1 -ExpandProperty Line
        $w = "$s\data\logs\worker-$($r.Id.Substring(0,8)).log"; $dbg = @(Select-String $w -Pattern 'DBG ----').Count
        "$n $($r.D) exit $($r.P.ExitCode) dbg $dbg $panic"; if ($panic -or $dbg) { Copy-Item $w "$s\log\race-$n-$($r.D).log" } }
}